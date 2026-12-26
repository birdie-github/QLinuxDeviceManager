const $ = id => document.getElementById(id);
const pureHex = /^(?:0[xX][0-9a-fA-F]+(?:\s*[–-]\s*0[xX][0-9a-fA-F]+)?|[0-9a-fA-F]{4,}\s+[–-]\s+[0-9a-fA-F]{4,})$/;
function isPureHex(value) { return typeof value === 'string' && pureHex.test(value.trim()); }
function el(tag, text, className) {
    const node = document.createElement(tag);
    if (text !== undefined) node.textContent = text;
    if (className) node.className = className;
    return node;
}

function startBrowser(provider) {
    let store = reports(provider);
    let {inventory, labels, load, prime, ready} = store;

    // Original line icons. Only fixed paths can enter SVG.
    const paths = {
        computer:'M2 4h20v13H2z M12 17v4m-5 0h10',
        group:'M2 5h8l2 3h10v12H2z',
        chip:'M5 5h14v14H5z M9 9h6v6H9z M9 2v3m6 0V2M9 19v3m6 0v-3M2 9h3m0 6H2m17 0h3m0-6h-3',
        disk:'M3 14l3-10h12l3 10v6H3z M3 14h18m-4 3h2m-6 0h2',
        network:'M8 2h8v6H8z M2 16h7v6H2z M15 16h7v6h-7z M12 8v4M5 16v-4h14v4',
        usb:'M12 19V3m-3 3 3-4 3 4M5 8v4l7 5m7-11v5l-7 4M10 19h4v3h-4z',
        audio:'M3 9h4l6-5v16l-6-5H3z M16 8q4 4 0 8m3-11q7 7 0 14',
        power:'M2 6h18v12H2z M22 10v4M5 12h5m-2.5-2.5v5M13 12h4'
    };
    function icon(node) {
        const key = node.icon ?? node.kind;
        if (Number.isInteger(key) && inventory.icons?.[key]) {
            const image = el('img');
            image.alt = '';
            image.src = 'data:image/png;base64,' + inventory.icons[key];
            return image;
        }
        const svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
        const path = document.createElementNS(svg.namespaceURI, 'path');
        path.setAttribute('d', Object.hasOwn(paths, key) ? paths[key] : paths.chip);
        svg.setAttribute('viewBox', '0 0 24 24');
        svg.setAttribute('aria-hidden', 'true');
        svg.append(path);
        return svg;
    }

    function renderBlock(block, depth = 0, parentTitle = '') {
        if (block.notice) return el('p', block.notice, 'notice');
        if (block.empty) return el('p', block.empty);
        if (block.fields) {
            const list = el('dl');
            for (const [key, value] of block.fields) {
                const row = el('div', undefined, key ? '' : 'single');
                if (key) row.append(el('dt', key));
                row.append(el('dd', value, isPureHex(value) ? 'mono' : ''));
                list.append(row);
            }
            return list;
        }
        if (block.headers) {
            const wrap = el('div', undefined, 'scroll');
            wrap.tabIndex = 0;
            const table = el('table');
            if (block.title && block.title !== parentTitle) table.append(el('caption', block.title));
            const head = table.createTHead().insertRow();
            for (const name of block.headers) {
                const column = el('th', name);
                column.scope = 'col';
                head.append(column);
            }
            const body = table.createTBody();
            for (const {cells} of block.rows) {
                const row = body.insertRow();
                for (const text of cells) {
                    const cell = row.insertCell();
                    cell.textContent = text;
                    if (isPureHex(text)) cell.className = 'mono';
                }
            }
            wrap.append(table);
            return wrap;
        }
        const group = el(depth ? 'div' : 'section');
        if (block.title) group.append(el(depth ? 'h4' : 'h3', block.title));
        for (const item of block.items) group.append(renderBlock(item, depth + 1, block.title || parentTitle));
        return group;
    }

    let advanced = false;
    function pageBody(page, full) {
        const body = el('div');
        if (full) body.append(el('h2', page.title));
        if (page.notice) body.append(renderBlock({notice:page.notice}));
        for (const item of page.items) body.append(renderBlock(item));
        if (page.mode === 'Rows' && page.rows?.length)
            body.append(renderBlock({items:[{headers:page.headers, rows:page.rows}]}));
        if (page.mode === 'Summary' && page.entries?.length && page.headers?.length)
            body.append(renderBlock({items:[{headers:page.headers, rows:page.entries}]}));
        for (const entry of page.entries || []) body.append(renderBlock(entry));
        if (!page.items.length && !page.entries?.length && !page.rows?.length && !page.values?.length &&
            (page.empty || !page.notice)) body.append(el('p', page.empty || labels.emptyPage));
        const values = page.values || [];
        if (values.length) {
            const card = el('section');
            const list = el('dl');
            const advancedRows = [];
            for (const value of values) {
                const row = el('div', undefined, value.label ? '' : 'single');
                const cls = value.preformatted ? 'preformatted' : isPureHex(value.text) ? 'mono' : '';
                const cell = el('dd', value.text, cls);
                if (value.preformatted) cell.tabIndex = 0;
                if (value.status) cell.append(el('small', value.status));
                if (value.label) row.append(el('dt', value.label), cell);
                else row.append(cell);
                if (value.advanced) advancedRows.push(row);
                list.append(row);
            }
            if (!full && advancedRows.length) {
                const bar = el('div', undefined, 'card-bar');
                const label = el('label');
                const toggle = el('input');
                toggle.type = 'checkbox';
                toggle.checked = advanced;
                for (const row of advancedRows) row.hidden = !advanced;
                toggle.onchange = () => {
                    advanced = toggle.checked;
                    for (const row of advancedRows) row.hidden = !advanced;
                };
                label.append(toggle, labels.advanced);
                bar.append(label);
                card.append(bar);
            }
            card.append(list);
            body.append(card);
        }
        return body;
    }

    let nodes = new Map();
    let links = [];
    let groups = [];
    let savedExpansion;
    let selected;
    let index;
    let reading;
    let detailScroll = 0;
    let sequence = 0;
    let activeAbort = null;
    let lastPartialNotice = '';
    let reportBuilt = false;
    let refreshButton = null;
    let exportButton = null;
    let redactInput = null;
    let redactText = null;
    let showAllInput = null;
    let showAllText = null;

    function partialNotice({failed, total, deviceTotal = total}) {
        if (!(failed > 0 && deviceTotal > 0)) return '';
        return (labels.partial || '%1 of %2 devices could not be read and are marked unavailable.')
            .replace('%1', failed).replace('%2', deviceTotal);
    }

    function applyLabels() {
        document.documentElement.lang = inventory.language || 'en';
        document.title = labels.title;
        for (const id of ['browse','read','print','expand','collapse','empty'])
            $(id).textContent = labels[id];
        $('filter').placeholder = labels.filter;
        for (const id of ['view','filter','tree'])
            $(id).setAttribute('aria-label', labels[id]);
        $('scope').textContent = [!inventory.overview && inventory.metadata, inventory.scope, inventory.credit].filter(Boolean).join(' · ');
        if (refreshButton) refreshButton.textContent = labels.refresh || 'Refresh';
        if (exportButton) exportButton.textContent = inventory.exportDialog.exportBtn;
        if (redactInput) redactInput.checked = !!inventory.redacted;
        if (redactText) redactText.textContent = labels.redact || 'Redact private info';
        if (showAllInput) showAllInput.checked = !!inventory.showAll;
        if (showAllText) showAllText.textContent = labels.showAll || 'Show all devices';
    }

    function setExpanded({toggle, box}, open) {
        if (!toggle) return; // Fixed computer root.
        toggle.setAttribute('aria-expanded', String(open));
        box.hidden = !open;
    }

    let filterTimer;
    function filterTree() {
        clearTimeout(filterTimer);
        const query = $('filter').value.trim().toLocaleLowerCase();
        if (query && !savedExpansion) savedExpansion = groups.map(item => !item.box.hidden);
        const matches = new Set();
        // Match disclosed rows independently, then retain their ancestors.
        for (const item of groups) item.visible = false;
        for (const {node,label,parent,searchName} of links) {
            const match = searchName.includes(query);
            const hidden = !match && node.id !== 'pc';
            if (label.hidden !== hidden) label.hidden = hidden;
            if (match && node.id !== 'pc') matches.add(node.id ?? node);
            if (match && parent) parent.visible = true;
        }
        for (let i = groups.length - 1; i >= 0; --i) {
            const {group,label,parent,visible} = groups[i];
            if (!group) continue;
            group.hidden = !!query && !visible && (!label.href || label.hidden);
            if (visible && parent) parent.visible = true;
            if (visible) label.hidden = false;
            if (query) setExpanded(groups[i], visible);
            else if (savedExpansion) setExpanded(groups[i], savedExpansion[i]);
        }
        if (!query) savedExpansion = null;
        $('empty').hidden = matches.size !== 0;
        $('count').textContent = labels.count.replace('%1', matches.size);
    }

    function buildTree() {
        nodes = new Map();
        links = [];
        groups = [];
        savedExpansion = null;
        const tree = document.createDocumentFragment();
        const stack = [];
        const rows = inventory.rows.slice();
        if (!inventory.overview && inventory.system && !rows.some(row => row.id === 'pc'))
            rows.unshift({name:labels.computer, kind:'computer', id:'pc', depth:0});
        for (let i = 0; i < rows.length; ++i) {
            const node = rows[i];
            if (!Number.isInteger(node.depth) || node.depth < 0 || node.depth > stack.length ||
                node.depth > 256 || (node.id && !/^(pc|d[0-9]+)$/.test(node.id))) throw new Error(labels.unsupported);
            stack.length = node.depth;
            const parent = stack.at(-1);
            const container = parent?.box || tree;
            const branch = rows[i+1]?.depth > node.depth;
            const label = el(node.id ? 'a' : 'span', undefined, 'node');
            label.append(icon(node), node.name);
            if (node.id || (inventory.overview && !branch && node.kind !== 'computer')) {
                const link = {node, label, parent, searchName:node.name.toLocaleLowerCase()};
                links.push(link);
                if (node.id) {
                    if (!nodes.has(node.id))
                        nodes.set(node.id, {...node, parents:stack.map(item => item.name), aliases:[]});
                    nodes.get(node.id).aliases.push(link);
                    label.href = inventory.overview ? '#system' : '#devices/' + node.id + '/0';
                }
            }
            if (branch) {
                // Keep the computer in the filter ancestry without a disclosure control.
                const fixed = !parent && (node.kind === 'computer' || node.id === 'pc');
                const group = fixed ? null : el('div', undefined, 'branch');
                const box = el('div', undefined, 'children');
                const toggle = fixed ? null : el('button', undefined, 'disclosure');
                const item = {group, box, toggle, name:node.name, parent, label};
                if (group) {
                    const row = el('div', undefined, 'branch-row');
                    toggle.type = 'button';
                    toggle.setAttribute('aria-label', node.name);
                    toggle.onclick = () => setExpanded(item, box.hidden);
                    setExpanded(item, !!node.open);
                    row.append(toggle);
                    // Only non-navigable categories use the label as part of the button.
                    if (node.id) row.append(label);
                    else toggle.append(label);
                    group.append(row, box);
                    container.append(group);
                } else container.append(label, box);
                groups.push(item);
                stack.push(item);
            } else container.append(label);
        }
        filterTree();
        $('tree').replaceChildren(tree);
    }

    function setLiveControlsBusy(busy) {
        if (refreshButton) refreshButton.disabled = busy;
        // A failed update discards the old revision. Only Refresh and options
        // can acquire a new one without relying on stale device IDs.
        const unavailable = busy || !nodes.size;
        for (const id of ['browse', 'read', 'print']) $(id).disabled = unavailable;
        if (exportButton) exportButton.disabled = unavailable;
        if (redactInput) redactInput.disabled = busy;
        if (showAllInput) showAllInput.disabled = busy;
    }

    let changingInventory = false;
    const inventoryUnavailable = () => changingInventory || (refreshButton && !nodes.size);
    async function applyLiveInventory(loadNext) {
        changingInventory = true;
        try {
            // Remove the previous revision immediately, including hidden print data.
            for (const id of ['tree', 'detail', 'report']) $(id).replaceChildren();
            clearTimeout(filterTimer);
            nodes.clear();
            links = [];
            groups = [];
            reportBuilt = false;
            if (activeAbort) activeAbort();
            ++sequence;
            setLiveControlsBusy(true);
            const nextInventory = await loadNext();
            provider.inventory = nextInventory;
            store = reports(provider);
            ({inventory, labels, load, prime, ready} = store);
            lastPartialNotice = '';
            reportBuilt = false;
            selected = undefined;
            index = 0;
            applyLabels();
            buildTree();
            changingInventory = false;
            if (nodes.size) await route();
            else showError(labels.empty);
        } catch {
            if (changingInventory) {
                nodes.clear();
                if (redactInput) redactInput.checked = !!inventory.redacted;
                if (showAllInput) showAllInput.checked = !!inventory.showAll;
            }
            showError(labels.stale || labels.missing);
        } finally {
            changingInventory = false;
            setLiveControlsBusy(false);
        }
    }

    // Live-only controls are added only when the provider supports them.
    // Offline standalone HTML files never render live-only controls.
    if (typeof provider.refresh === 'function') {
        const dismiss = el('button', '×');
        dismiss.id = 'dismiss-footer';
        dismiss.setAttribute('aria-label', labels.dismissFooter || 'Hide inventory footer');
        dismiss.onclick = () => { $('footer').className = 'dismissed'; };
        $('footer').append(dismiss);

        const printBtn = $('print');
        refreshButton = el('button', labels.refresh || 'Refresh');
        refreshButton.id = 'refresh';
        refreshButton.onclick = () => applyLiveInventory(() => provider.refresh());
        if (printBtn?.parentElement) printBtn.parentElement.insertBefore(refreshButton, printBtn);
        else $('view')?.parentElement?.append(refreshButton);
    }

    if (typeof provider.exportReport === 'function') {
        const printBtn = $('print');
        exportButton = el('button', inventory.exportDialog.exportBtn);
        exportButton.id = 'exportBtn';
        const ui = inventory.exportDialog;
        let exportDialog = null;
        let exportBusy = false;
        let cancelExport = null;

        function openExportDialog() {
            if (!exportDialog) {
                exportDialog = el('dialog', undefined, 'export-dialog');
                const heading = el('h2', ui.exportTitle);

                heading.id = 'export-title';
                exportDialog.setAttribute('aria-labelledby', heading.id);

                const makeOption = (text, format) => {
                    const wrap = el('label', undefined, 'export-opt');
                    const input = el('input');
                    input.type = format ? 'radio' : 'checkbox';
                    if (format) {
                        input.name = 'exportFormat';
                        input.value = format;
                    }
                    const span = el('span', text);
                    wrap.append(input, span);
                    return {wrap, input, span};
                };

                const incField = el('fieldset');
                incField.append(el('legend', ui.exportInclude));
                const sysOpt = makeOption(ui.exportSystem);
                const sysHint = el('p', ui.exportSystemHint, 'export-hint');
                const treeOpt = makeOption(ui.exportTree);
                const treeHint = el('p', '', 'export-hint');
                const filterOpt = makeOption('');
                filterOpt.wrap.className = 'export-opt export-sub';
                incField.append(sysOpt.wrap, sysHint, treeOpt.wrap, treeHint, filterOpt.wrap);

                const privField = el('fieldset');
                privField.append(el('legend', ui.exportPrivacy));
                const redOpt = makeOption(ui.exportRedact);
                const redHint = el('p', '', 'export-hint');
                privField.append(redOpt.wrap, redHint);

                const fmtField = el('fieldset');
                fmtField.append(el('legend', ui.exportFormat));
                const formats = ui.formats.map(({label, id}) => makeOption(label, id));
                const selectedFormat = () => formats.find(opt => opt.input.checked).input.value;
                const htmlHint = el('p', ui.exportHtmlHint, 'export-hint');
                const detailedOpt = makeOption(ui.exportDetails);
                const detailedHint = el('p', ui.exportDetailsHint, 'export-hint');
                const iconsOpt = makeOption(ui.exportIcons);
                iconsOpt.wrap.className = 'export-opt export-sub';
                fmtField.append(...formats.map(opt => opt.wrap), htmlHint, iconsOpt.wrap, detailedOpt.wrap, detailedHint);

                const statusEl = el('p', '', 'export-status');
                statusEl.setAttribute('role', 'status');
                statusEl.id = 'export-status';
                const progressEl = el('progress', undefined, 'export-progress');
                progressEl.setAttribute('aria-labelledby', statusEl.id);
                progressEl.hidden = true;

                const actions = el('div', undefined, 'export-actions');
                const cancelBtn = el('button', labels.cancel || 'Cancel');
                cancelBtn.type = 'button';
                const downloadBtn = el('button', ui.download, 'primary');
                downloadBtn.type = 'button';
                actions.append(cancelBtn, downloadBtn);

                exportDialog.append(heading, incField, privField, fmtField, statusEl, progressEl, actions);
                document.body.append(exportDialog);

                const htmlTree = () => selectedFormat() === 'html' && treeOpt.input.checked;
                const withDetails = () => treeOpt.input.checked && detailedOpt.input.checked;

                const syncState = () => {
                    const any = sysOpt.input.checked || treeOpt.input.checked;
                    const detailed = withDetails();
                    const activeQuery = $('filter').value.trim();
                    filterOpt.wrap.hidden = !activeQuery;
                    if (activeQuery) {
                        const shown = activeQuery.length > 48 ? activeQuery.slice(0, 47) + '…' : activeQuery;
                        filterOpt.span.textContent = ui.exportFilter.replace('%1', () => shown);
                        filterOpt.wrap.title = activeQuery.length > 48 ? activeQuery : '';
                    }
                    for (const opt of [sysOpt, treeOpt, redOpt, ...formats])
                        opt.input.disabled = exportBusy;
                    htmlHint.hidden = selectedFormat() !== 'html';
                    detailedOpt.input.disabled = exportBusy || !treeOpt.input.checked;
                    filterOpt.input.disabled = exportBusy || !treeOpt.input.checked;
                    iconsOpt.input.disabled = exportBusy || !htmlTree();
                    downloadBtn.disabled = exportBusy || !any;

                    const filtered = !filterOpt.wrap.hidden && filterOpt.input.checked;
                    let tHint = filtered ? ui.exportFiltered : ui.exportByType;
                    if (detailed) tHint += ui.exportPassive;
                    treeHint.textContent = tHint;

                    redHint.textContent = detailed
                        ? ui.exportDetailedPrivacy
                        : ui.exportCompactPrivacy;
                };

                for (const opt of [sysOpt, treeOpt, filterOpt, ...formats, detailedOpt])
                    opt.input.onchange = syncState;

                const closeDialog = () => {
                    if (typeof exportDialog.close === 'function') exportDialog.close();
                    else exportDialog.open = false;
                    exportButton.focus();
                };

                cancelBtn.onclick = () => {
                    if (exportBusy) {
                        if (cancelExport) cancelExport();
                        cancelBtn.disabled = true;
                        statusEl.textContent = ui.exportCancelling;
                        return;
                    }
                    closeDialog();
                };

                exportDialog.addEventListener('cancel', event => {
                    event.preventDefault();
                    cancelBtn.click(); // Same cancellation and focus path as the button.
                });

                downloadBtn.onclick = async () => {
                    if (exportBusy) return;
                    exportBusy = true;
                    cancelExport = null;
                    statusEl.className = 'export-status';
                    statusEl.textContent = withDetails()
                        ? (labels.loading || 'Loading…')
                        : ui.exportGenerating;
                    progressEl.removeAttribute('value');
                    progressEl.hidden = !withDetails();
                    syncState();

                    try {
                        const activeQuery = $('filter').value.trim();
                        const useQuery = (treeOpt.input.checked && !filterOpt.wrap.hidden && filterOpt.input.checked) ? activeQuery : '';
                        const outcome = await provider.exportReport(
                            {
                                format: selectedFormat(),
                                detailed: withDetails(),
                                includeSystem: sysOpt.input.checked,
                                includeTree: treeOpt.input.checked,
                                redact: redOpt.input.checked,
                                includeIcons: htmlTree() && iconsOpt.input.checked,
                                query: useQuery
                            },
                            (completed, total, current) => {
                                if (total > 0) {
                                    progressEl.max = total;
                                    progressEl.value = completed;
                                    const base = (labels.collecting || 'Collecting %1 of %2…')
                                        .replace('%1', completed).replace('%2', total);
                                    statusEl.textContent = current ? base + ' ' + current : base;
                                } else {
                                    statusEl.textContent = labels.loading || 'Loading…';
                                }
                            },
                            fn => { cancelExport = fn; }
                        );

                        exportBusy = false;
                        cancelExport = null;
                        cancelBtn.disabled = false;
                        progressEl.hidden = true;
                        syncState();

                        if (!outcome || outcome.status === 'cancelled') {
                            statusEl.textContent = ui.exportCancelled;
                            return;
                        }
                        if (outcome.status === 'stale') {
                            statusEl.className = 'export-status notice';
                            statusEl.textContent = labels.stale || 'The inventory has changed. Reload the report.';
                            return;
                        }
                        if (outcome.status !== 'complete' || !outcome.blob) {
                            statusEl.className = 'export-status notice';
                            statusEl.textContent = outcome.message || ui.exportFailed;
                            return;
                        }

                        const url = URL.createObjectURL(outcome.blob);
                        const link = el('a');
                        link.href = url;
                        link.download = outcome.filename || 'hardware-report.html';
                        link.hidden = true;
                        document.body.append(link);
                        link.click();
                        link.remove();
                        setTimeout(() => URL.revokeObjectURL(url), 1000);

                        const partialMsg = partialNotice(outcome);
                        if (partialMsg) {
                            statusEl.className = 'export-status notice';
                            statusEl.textContent = ui.exportSaved.replace('%2', () => partialMsg).replace('%1', () => link.download);
                        } else {
                            statusEl.textContent = '';
                            closeDialog();
                        }
                    } catch {
                        exportBusy = false;
                        cancelExport = null;
                        cancelBtn.disabled = false;
                        progressEl.hidden = true;
                        syncState();
                        statusEl.className = 'export-status notice';
                        statusEl.textContent = ui.exportFailed;
                    }
                };

                exportDialog._prepare = () => {
                    const defaults = ui.defaults;
                    sysOpt.input.checked = defaults.includeSystem;
                    treeOpt.input.checked = defaults.includeTree;
                    filterOpt.input.checked = defaults.filtered;
                    redOpt.input.checked = defaults.redact;
                    for (const opt of formats) opt.input.checked = opt.input.value === defaults.format;
                    detailedOpt.input.checked = defaults.detailed;
                    iconsOpt.input.checked = defaults.includeIcons;
                    statusEl.className = 'export-status';
                    statusEl.textContent = '';
                    progressEl.hidden = true;
                    cancelBtn.disabled = false;
                    syncState();
                };
            }

            exportDialog._prepare();
            if (typeof exportDialog.showModal === 'function') exportDialog.showModal();
            else exportDialog.open = true;
        }

        exportButton.onclick = openExportDialog;
        if (printBtn?.parentElement) printBtn.parentElement.insertBefore(exportButton, printBtn);
        else $('view')?.parentElement?.append(exportButton);
    }

    if (typeof provider.setOptions === 'function') {
        const redactWrap = el('label', undefined, 'header-toggle');
        redactInput = el('input');
        redactInput.id = 'redact';
        redactInput.type = 'checkbox';
        redactInput.checked = !!inventory.redacted;
        redactText = el('span', labels.redact || 'Redact private info');
        redactWrap.append(redactInput, redactText);
        redactInput.onchange = () => applyLiveInventory(() => provider.setOptions({redact: redactInput.checked}));
        const anchor = refreshButton || $('print');
        if (anchor?.parentElement) anchor.parentElement.insertBefore(redactWrap, anchor);
        else $('view')?.parentElement?.append(redactWrap);

        const showAllWrap = el('label', undefined, 'tool-toggle');
        showAllInput = el('input');
        showAllInput.id = 'showAll';
        showAllInput.type = 'checkbox';
        showAllInput.checked = !!inventory.showAll;
        showAllText = el('span', labels.showAll || 'Show all devices');
        showAllWrap.append(showAllInput, showAllText);
        showAllInput.onchange = () => applyLiveInventory(() => provider.setOptions({showAll: showAllInput.checked}));
        const expandBtn = $('expand');
        if (expandBtn?.parentElement) expandBtn.parentElement.insertBefore(showAllWrap, expandBtn);
    }

    applyLabels();
    const captureWarning = partialNotice(provider);
    if (captureWarning) $('view').parentElement.append(el('span', captureWarning, 'notice'));
    buildTree();
    $('filter').oninput = () => {
        clearTimeout(filterTimer);
        if (links.length < 500 || !$('filter').value) filterTree();
        else filterTimer = setTimeout(filterTree, 100);
    };
    for (const [id, open] of [['expand', true], ['collapse', false]]) {
        $(id).onclick = () => {
            for (const item of groups) setExpanded(item, open);
        };
    }

    // An overview contains only the captured tree and optional system pages.
    // Render one printable document, without device routes or property requests.
    if (inventory.overview) {
        $('view').hidden = true;
        const report = $('report');
        report.hidden = false;
        const content = el('article', undefined, 'overview');
        report.append(content);
        content.append(el('h1', labels.title), el('small', inventory.metadata));
        const contents = el('nav');
        contents.setAttribute('aria-label', labels.pages);
        content.append(contents);
        const heading = (id, text) => {
            const link = el('a', text);
            link.href = '#' + id;
            contents.append(link);
            const title = el('h2', text);
            title.id = id;
            content.append(title);
        };
        if (inventory.system) {
            const pages = load('pc');
            for (const [i, page] of pages.entries()) {
                heading(i ? 'page-' + i : 'system', page.title);
                content.append(pageBody(page, false));
            }
        }
        if (inventory.includeTree) {
            heading('inventory', labels.tree);
            content.append($('inventory-tree'));
        }
        $('print').onclick = () => window.print();
        const top = el('a', labels.backToTop || '↑');
        top.href = '#report';
        content.append(top);
        let printState;
        window.addEventListener('beforeprint', () => {
            if (printState) return;
            printState = {query: $('filter').value};
            $('filter').value = '';
            filterTree();
            printState.closed = groups.filter(item => item.box.hidden);
            for (const item of printState.closed) setExpanded(item, true);
        });
        window.addEventListener('afterprint', () => {
            if (!printState) return;
            for (const item of printState.closed) setExpanded(item, false);
            $('filter').value = printState.query;
            printState = null;
            filterTree();
        });
        return;
    }

    function article(node) {
        const result = el('article');
        const heading = el('div', undefined, 'identity');
        const title = el('div');
        title.append(el('small', node.parents.join(' / ') || labels.system), el('h1', node.name));
        heading.append(icon(node), title);
        result.append(heading);
        return result;
    }

    function navigate(full, id, tab) {
        location.hash = [full ? 'document' : 'devices', id, tab].join('/');
    }
    function showDevice(node, items) {
        const result = article(node);
        const tabs = el('div', undefined, 'tabs');
        tabs.setAttribute('role', 'tablist');
        tabs.setAttribute('aria-label', labels.pages);
        const body = pageBody(items[index], false);
        body.id = 'panel';
        body.tabIndex = 0;
        body.setAttribute('role', 'tabpanel');
        body.setAttribute('aria-labelledby', 'tab' + index);
        items.forEach((page, i) => {
            const button = el('button', page.title);
            button.id = 'tab' + i;
            button.tabIndex = i === index ? 0 : -1;
            button.setAttribute('role', 'tab');
            button.setAttribute('aria-controls', 'panel');
            button.setAttribute('aria-selected', i === index);
            button.onclick = () => navigate(false, selected, i);
            button.onkeydown = event => {
                const target = {ArrowRight:i+1, ArrowLeft:i-1, Home:0, End:items.length-1}[event.key];
                if (target === undefined) return;
                event.preventDefault();
                navigate(false, selected, (target + items.length) % items.length);
            };
            tabs.append(button);
        });
        result.append(tabs, body);
        const refocus = document.activeElement?.matches('[role=tab]');
        $('detail').replaceChildren(result);
        $('detail').scrollTop = 0;
        if (refocus) tabs.children[index].focus();
    }

    function fillReport() {
        if (reportBuilt) return;
        const fragment = document.createDocumentFragment();
        // The header is hidden in print.
        if (captureWarning) fragment.append(el('p', captureWarning, 'notice print-only'));
        if (lastPartialNotice) fragment.append(el('p', lastPartialNotice, 'notice'));
        for (const [id, node] of nodes) {
            const result = article(node);
            result.id = 'record-' + id;
            const pages = load(id);
            for (const page of pages) result.append(pageBody(page, true));
            fragment.append(result);
        }
        $('report').replaceChildren(fragment);
        reportBuilt = true;
    }

    function showBulkProgress(container, onCancel) {
        const box = el('section', undefined, 'bulk-progress');
        const text = el('p');
        text.setAttribute('role', 'status');
        const actions = el('div', undefined, 'card-bar');
        const cancelBtn = el('button', labels.cancel || 'Cancel');
        cancelBtn.onclick = () => {
            cancelBtn.disabled = true;
            onCancel();
        };
        actions.append(cancelBtn);
        box.append(text, actions);
        container.replaceChildren(box);
        text.textContent = labels.loading;
        return (completed, total, current) => {
            const base = (labels.collecting || 'Collecting %1 of %2…')
                .replace('%1', completed).replace('%2', total);
            text.textContent = current ? base + ' ' + current : base;
        };
    }

    async function collectAll(ticket, progressContainer) {
        if (activeAbort) { activeAbort(); activeAbort = null; }
        lastPartialNotice = '';
        let allReady = true;
        for (const id of nodes.keys()) {
            if (!ready(id)) { allReady = false; break; }
        }
        if (allReady) return ticket === sequence;

        if (typeof provider.collectAll === 'function') {
            let aborted = false;
            const cancelFns = [];
            const abort = () => {
                aborted = true;
                while (cancelFns.length) cancelFns.pop()();
            };
            activeAbort = abort;
            const scroll = progressContainer?.scrollTop;
            const cancelled = () => {
                if (ticket !== sequence || !progressContainer) return;
                if (reading) {
                    progressContainer.replaceChildren(el('p', labels.cancelled || 'Collection cancelled.', 'notice'));
                    return;
                }
                // Print all temporarily replaced the active device, possibly mid-load.
                return route(scroll).catch(() => showError(labels.unsupported));
            };
            const updateProgress = progressContainer
                ? showBulkProgress(progressContainer, () => {
                    if (ticket !== sequence) return;
                    activeAbort = null;
                    abort();
                    cancelled();
                }) : () => {};
            try {
                const outcome = await provider.collectAll(
                    (completed, total, current) => {
                        if (!aborted && ticket === sequence) updateProgress(completed, total, current);
                    },
                    fn => cancelFns.push(fn)
                );
                if (activeAbort === abort) activeAbort = null;
                if (aborted || ticket !== sequence) return false;
                if (!outcome || outcome.status === 'cancelled') {
                    await cancelled();
                    return false;
                }
                if (outcome.status === 'stale') {
                    if (progressContainer) progressContainer.replaceChildren(el('p', labels.stale, 'notice'));
                    return false;
                }
                if (outcome.status !== 'complete') {
                    if (progressContainer) progressContainer.replaceChildren(el('p', outcome.message || labels.missing, 'notice'));
                    return false;
                }
                if (outcome.system) prime('pc', outcome.system);
                for (const [id, reply] of Object.entries(outcome.devices || {}))
                    prime(id, reply);
                lastPartialNotice = partialNotice(outcome);
                return ticket === sequence;
            } catch {
                if (activeAbort === abort) activeAbort = null;
                if (!aborted && progressContainer && ticket === sequence)
                    progressContainer.replaceChildren(el('p', labels.missing, 'notice'));
                return false;
            }
        }

        for (const id of nodes.keys()) {
            if (ticket !== sequence) return false;
            if (!ready(id)) await load(id);
        }
        return ticket === sequence;
    }

    async function route(restoreScroll) {
        if (inventoryUnavailable()) return;
        const ticket = ++sequence;
        if (activeAbort) { activeAbort(); activeAbort = null; }
        const [mode, id, position] = location.hash.slice(1).split('/');
        const previous = selected;
        const previousTab = index;
        const wasReading = reading;
        reading = mode === 'document';
        selected = nodes.has(id) ? id : nodes.keys().next().value;
        if (!selected) return showError(labels.empty);
        $('browse').setAttribute('aria-pressed', !reading);
        $('read').setAttribute('aria-pressed', reading);
        if (!wasReading && reading) detailScroll = $('detail').scrollTop;
        $('workspace').hidden = reading;
        $('report').hidden = !reading;
        if (previous !== selected) {
            for (const {label} of nodes.get(previous)?.aliases || []) label.removeAttribute('aria-current');
            const {aliases} = nodes.get(selected);
            for (const {label} of aliases) label.setAttribute('aria-current', 'page');
            // Prefer an already visible alias. Never reveal a filtered-out branch.
            const candidates = aliases.filter(link => !link.label.hidden);
            const visible = candidates.some(({parent}) => {
                for (let item = parent; item; item = item.parent)
                    if (item.box.hidden || item.group?.hidden) return false;
                return true;
            });
            if (!visible && candidates.length) {
                const {label, parent} = candidates[0];
                for (let item = parent; item?.group; item = item.parent) setExpanded(item, true);
                label.scrollIntoView({block:'nearest'});
            }
        }
        if (reading) {
            $('detail').replaceChildren();
            reportBuilt = false;
            if (!await collectAll(ticket, $('report'))) return;
            if (ticket !== sequence) return;
            fillReport();
            const anchor = $('record-' + selected);
            if (anchor) anchor.scrollIntoView();
        } else {
            const reply = load(selected);
            if (reply.then) {
                const loading = el('p');
                loading.setAttribute('role', 'status');
                $('detail').replaceChildren(loading);
                loading.textContent = labels.loading;
            }
            const items = reply.then ? await reply : reply;
            if (ticket !== sequence) return;
            index = Number(position);
            if (!Number.isInteger(index) || !items[index]) index = 0;
            reportBuilt = false;
            $('report').replaceChildren();
            showDevice(nodes.get(selected), items);
            if (restoreScroll !== undefined) $('detail').scrollTop = restoreScroll;
            else if (wasReading && selected === previous && index === previousTab)
                $('detail').scrollTop = detailScroll;
        }
    }
    $('browse').onclick = () => navigate(false, selected, index);
    $('read').onclick = () => navigate(true, selected, index);
    $('print').onclick = async () => {
        if (inventoryUnavailable()) return;
        const ticket = ++sequence;
        const container = reading ? $('report') : $('detail');
        if (await collectAll(ticket, container)) {
            if (!reading && selected && ready(selected)) {
                const items = load(selected);
                if (!items.then) showDevice(nodes.get(selected), items);
            }
            window.print();
        }
    };
    window.addEventListener('beforeprint', () => {
        if (inventoryUnavailable()) return;
        // Native print is synchronous. Offline loads resolve in this call.
        for (const id of nodes.keys()) {
            if (!ready(id) && load(id).then) {
                $('report').replaceChildren(el('p', labels.printHint));
                return;
            }
        }
        fillReport();
    });
    window.addEventListener('afterprint', () => {
        if (inventoryUnavailable()) return;
        if (!reading) {
            reportBuilt = false;
            $('report').replaceChildren();
        }
    });
    const update = () => route().catch(() => showError(labels.unsupported));
    window.addEventListener('hashchange', update);
    return update();
}

function showError(message) {
    $('workspace').hidden = true;
    $('report').hidden = false;
    $('report').replaceChildren(el('p', message, 'notice'));
}
