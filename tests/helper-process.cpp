#include "core/helperprocess.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QThread>
#include <cerrno>
#include <cstring>
#include <unistd.h>

int main(int argc, char **argv)
{
    if (argc == 2) {
        if (!std::strcmp(argv[1], "sleep")) { sleep(5); return 0; }
        if (!std::strcmp(argv[1], "fail")) return 1;
        return write(STDOUT_FILENO, "data", 4) == 4 ? 0 : 1;
    }
    QCoreApplication app(argc, argv);
    static HelperProcess helper;
    auto path = QFile::encodeName(app.applicationFilePath());
    const auto run = [&](QByteArray mode, int limit, int timeout) {
        char *args[] = {path.data(), mode.data(), nullptr};
        return helper.run(args, timeout, limit);
    };
    if (run("ok", 4, 2000).bytes != "data") return 1;
    if (run("fail", 4, 2000).error != EPROTO) return 2;
    char fail[] = "fail";
    char *args[] = {path.data(), fail, nullptr};
    int status = -1;
    if (helper.run(args, 2000, 4, -1, true, &status).error || status != 1) return 6;
    if (run("sleep", 4, 50).error != ETIMEDOUT) return 3;
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 2000) {
        const auto reply = run("ok", 3, 2000);
        if (reply.error == EOVERFLOW && reply.bytes.isEmpty()) return 0;
        if (reply.error != EAGAIN) return 4;
        QThread::msleep(10);
    }
    return 5;
}
