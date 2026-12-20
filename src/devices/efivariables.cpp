#include "efivariables.h"
#include <QFile>
#include <QHash>
#include <QResource>
#include <QRegularExpression>
#include <QStringList>
#include <QStringView>
#include <QThread>
#include <algorithm>
#include <dirent.h>
#include <fcntl.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

// Explicit initialization keeps the resource linked from the static core library.
static const QHash<QString, QString> &efiPreferredSpellings()
{
    static const QHash<QString, QString> spellings = [] {
        Q_INIT_RESOURCE(uefi_spellings);
        QHash<QString, QString> result;
        QFile file(QStringLiteral(":/device-names/uefi-acronyms.txt"));
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return result;
        while (!file.atEnd()) {
            const QString word = QString::fromUtf8(file.readLine()).trimmed();
            if (word.isEmpty() || word.startsWith(QLatin1Char('#'))) continue;
            result.insert(word.toLower(), word);
        }
        return result;
    }();
    return spellings;
}

bool splitEfiVariableFilename(const QString &filename, QString &name, QString &guid)
{
    name.clear();
    guid.clear();
    static const QRegularExpression pattern(QStringLiteral(
        "^(.+)-([0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12})$"));
    const auto match = pattern.match(filename);
    if (!match.hasMatch()) return false;
    name = match.captured(1);
    guid = match.captured(2).toLower();
    return true;
}
QString efiVariableLabel(const QString &name)
{
    // Preserve standard mixed-case spellings before applying case boundaries.
    // Unknown capital runs remain intact; this does not decode vendor meanings.
    static const QStringList preserved = [] {
        QStringList result;
        for (const QString &word : efiPreferredSpellings()) {
            // Only mixed-case terms need protection from word splitting.
            if (word != word.toUpper() && word != word.toLower()) result.append(word);
        }
        // Prefer the longest match if the data contains overlapping terms.
        std::sort(result.begin(), result.end(), [](const QString &a, const QString &b) {
            return a.size() > b.size();
        });
        return result;
    }();
    const QStringView nameView(name);
    const auto preservedAt = [nameView](qsizetype offset) -> const QString * {
        for (const QString &word : preserved) {
            const qsizetype end = offset + word.size();
            if (end <= nameView.size()
                && nameView.sliced(offset, word.size()) == word
                && (end == nameView.size() || !nameView.at(end).isLower())) {
                return &word;
            }
        }
        return nullptr;
    };
    QStringList words;
    int offset = 0;
    while (offset < name.size()) {
        if (name[offset].isSpace() || name[offset] == '_' || name[offset] == '-') { ++offset; continue; }
        if (const QString *preservedWord = preservedAt(offset)) {
            words.append(*preservedWord);
            offset += static_cast<int>(preservedWord->size());
            continue;
        }
        const int start = offset++;
        while (offset < name.size()) {
            const QChar previous = name[offset - 1], current = name[offset];
            if (current.isSpace() || current == '_' || current == '-' || preservedAt(offset)) break;
            const bool nextLower = offset + 1 < name.size() && name[offset + 1].isLower();
            if ((previous.isLower() && current.isUpper())
                || (previous.isUpper() && current.isUpper() && nextLower)
                || (previous.isDigit() && current.isUpper() && nextLower)) break;
            ++offset;
        }
        const QString word = name.mid(start, offset - start);
        // This known compound joins an identifier and endorsement-key acronym.
        // Preserve other runs, including EDID, UUID and ordinary words like IDLE.
        if (word == "IDEK") {
            words.append("ID");
            words.append(word.mid(2));
        } else words.append(word);
    }
    for (QString &word : words) {
        const auto spelling = efiPreferredSpellings().constFind(word.toLower());
        if (spelling != efiPreferredSpellings().cend()) {
            word = spelling.value();
            continue;
        }
        // Only ASCII letters qualify: digits and punctuation are not consonants.
        const bool consonantsOnly = !word.isEmpty()
            && std::all_of(word.cbegin(), word.cend(), [](QChar character) {
                return character.unicode() < 128
                    && QLatin1String("bcdfghjklmnpqrstvwxyz").contains(character.toLower());
            });
        if (consonantsOnly)
            word = word.toUpper();
    }
    QString label = words.join(' ');
    static const QRegularExpression boot(QStringLiteral("^(Boot|Driver|SysPrep)([0-9a-fA-F]{4})$"));
    const auto match = boot.match(name);
    if (match.hasMatch()) label = (match.captured(1) == "SysPrep" ? QStringLiteral("Sys Prep") : match.captured(1))
        + ' ' + match.captured(2);
    return label.simplified();
}
void appendEfiVariables(Inventory &inventory)
{
    const QString directory = QStringLiteral("/sys/firmware/efi/efivars");
    const QByteArray encoded = directory.toUtf8();
    const int fd = open(encoded.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return; // EFI/efivarfs may be absent or unavailable to this account.
    DIR *raw = fdopendir(fd);
    if (!raw) { close(fd); return; }
    const auto closeDirectory = [](DIR *directory) { closedir(directory); };
    std::unique_ptr<DIR, decltype(closeDirectory)> entries(raw, closeDirectory);
    QVector<Device> variables;
    int examined = 0;
    while (!QThread::currentThread()->isInterruptionRequested()) {
        const dirent *entry = readdir(entries.get());
        if (!entry) break;
        const QByteArray filename(entry->d_name);
        if (filename == "." || filename == "..") continue;
        if (++examined > 4096) { ++inventory.skipped; break; }
        struct stat info {};
        if (fstatat(dirfd(entries.get()), entry->d_name, &info, AT_SYMLINK_NOFOLLOW) != 0) {
            ++inventory.skipped;
            continue;
        }
        // Root execution must not broaden the public inventory. Never follow links.
        if (!S_ISREG(info.st_mode) || !(info.st_mode & S_IROTH)) continue;
        QString name, guid;
        if (!splitEfiVariableFilename(QString::fromUtf8(filename), name, guid)) continue;
        Device d;
        d.path = directory + '/' + QString::fromUtf8(filename);
        d.parentPath = directory;
        d.sysname = QString::fromUtf8(filename);
        d.subsystem = "efivarfs";
        d.category = "efi";
        d.hidden = true; // Firmware records follow the virtual/internal visibility toggle.
        d.name = name;
        d.nameSource = "UEFI variable filename; contents not read";
        d.properties.insert("EFI_VENDOR_GUID", guid);
        d.incarnation = QStringLiteral("%1:%2").arg(static_cast<qulonglong>(info.st_dev))
            .arg(static_cast<qulonglong>(info.st_ino));
        variables.append(std::move(d));
    }
    std::sort(variables.begin(), variables.end(), [](const Device &a, const Device &b) { return a.path < b.path; });
    for (auto &d : variables) inventory.devices.append(std::move(d));
}
