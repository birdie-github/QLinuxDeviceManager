// Optional Node regression check. No package installation or browser required.
'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const read = name => fs.readFileSync(__dirname + '/../../resources/embedded/web/' + name, 'utf8');
const scripts = new vm.Script(read('provider.js') + '\n' + read('browser.js'));
const inputPath = process.argv[2] || __dirname + '/snapshot.json';
const rawInput = fs.readFileSync(inputPath, 'utf8');
function loadSnapshot(text) {
    const marker = '<script id="snapshot" type="application/json">';
    const start = text.indexOf(marker);
    if (start < 0) return JSON.parse(text);
    const payloadStart = start + marker.length;
    const end = text.indexOf('</script>', payloadStart);
    assert.ok(end > payloadStart, 'Packaged HTML must contain a closed snapshot script block');
    const payload = text.slice(payloadStart, end);
    assert.ok(!payload.includes('<'), 'Embedded snapshot JSON must escape literal less-than signs');
    return JSON.parse(payload);
}
const snapshot = loadSnapshot(rawInput);

// Only the DOM operations used by the shared assets. Layout and print CSS
// need a real browser. Capture strings separately from element children.
class Element {
    constructor(tag) {
        this.tag = tag;
        this.textContent = this.value = '';
        this.children = [];
    }
    append(...children) {
        for (const child of children) {
            if (typeof child === 'string') this.textContent += child;
            else if (child.tag === '#fragment') {
                for (const item of child.children) this.append(item);
                child.children = [];
            } else {
                child.parentElement = this;
                this.children.push(child);
            }
        }
    }
    insertBefore(node, ref) {
        node.parentElement = this;
        const idx = this.children.indexOf(ref);
        if (idx < 0) this.children.push(node);
        else this.children.splice(idx, 0, node);
    }
    replaceChildren(...children) { this.children = []; this.append(...children); }
    setAttribute(key, value) { this[key] = value; }
    removeAttribute(key) { delete this[key]; }
    get firstElementChild() { return this.children[0]; }
    matches() { return this.role === 'tab'; }
    scrollIntoView() {}
    addEventListener(name, handler) { this[name] = handler; }
    showModal() { this.open = true; }
    close() { this.open = false; }
    click() { if (!this.disabled) this.onclick(); }
    focus() { this.focused = true; }
    all() { return [this, ...this.children.flatMap(c => c.all())]; }
    add(tag) { const e = new Element(tag); this.append(e); return e; }
    createTHead() { return this.add('thead'); }
    createTBody() { return this.add('tbody'); }
    insertRow() { return this.add('tr'); }
    insertCell() { return this.add('td'); }
}

async function run(data, asyncProvider, checkNested = false) {
    const root = new Element('html');
    const ids = new Map();
    for (const [,id] of read('index.html').matchAll(/ id="(.*?)"/g))
        ids.set(id, root.add(id));
    const get = id => ids.get(id) || root.all().find(node => node.id === id);
    const document = {body:root, documentElement:root, activeElement:root, getElementById:get,
        createDocumentFragment:() => new Element('#fragment'),
        createElement:tag => new Element(tag), createElementNS:(_,tag) => new Element(tag)};
    const window = {addEventListener(key, fn) { this[key] = fn; }};
    const location = {hash:''};
    const timers = new Set();
    const context = {document, location, window,
        setTimeout(fn) { timers.add(fn); return fn; },
        clearTimeout(fn) { timers.delete(fn); }};
    function applyFilter() {
        get('filter').oninput();
        for (const fn of [...timers]) fn();
        assert.equal(timers.size, 0);
    }
    scripts.runInNewContext(context);
    const {inventory, devices} = data;
    if (asyncProvider) {
        inventory.exportDialog = {
            exportTitle:'Export test', exportFilter:'Filtered %1', exportCancelled:'Cancelled by user',
            defaults:{format:'text', includeSystem:true, includeTree:true, redact:true,
                      detailed:false, includeIcons:false, filtered:false}
        };
    }
    const provider = asyncProvider ? {
        inventory,
        system: async () => data.system,
        device: async id => devices[id],
        refresh: async () => inventory,
        setOptions: async () => inventory,
        collectAll: async onProgress => {
            onProgress(1, 1, '');
            return {status: 'complete', system: data.system, devices, failed: 0, total: Object.keys(devices || {}).length};
        },
        exportReport: async () => ({status: 'cancelled'})
    } : context.embedded(data);
    if (inventory.overview)
        provider.device = () => assert.fail('Overview attempted to collect device properties');
    await context.startBrowser(provider);
    if (inventory.overview) {
        assert.equal(get('report').hidden, false);
        assert.equal(get('view').hidden, true);
        const sections = get('report').all().filter(n => n.tag === 'h2');
        assert.equal(sections.length, (data.system?.pages.length || 0) + Number(inventory.includeTree));
        const tree = get('tree').all();
        assert.ok(!tree.some(n => n.href?.includes('devices/')));
        assert.equal(tree.filter(n => n.className === 'node').length, inventory.rows.length);
        get('collapse').onclick();
        const branches = tree.filter(n => n.className === 'disclosure');
        window.beforeprint();
        assert.ok(branches.every(n => n['aria-expanded'] === 'true'));
        window.afterprint();
        assert.ok(branches.every(n => n['aria-expanded'] === 'false'));
        get('filter').value = 'no-such-device-123456789';
        applyFilter();
        assert.equal(get('empty').hidden, false);
        window.beforeprint();
        assert.equal(get('filter').value, '');
        window.afterprint();
        assert.equal(get('filter').value, 'no-such-device-123456789');
        return;
    }
    assert.equal(Boolean(get('dismiss-footer')), Boolean(asyncProvider));
    if (asyncProvider) {
        assert.ok(get('dismiss-footer')['aria-label']);
        get('dismiss-footer').click();
        assert.equal(get('footer').className, 'dismissed');
        await get('refresh').onclick();
        assert.equal(get('footer').className, 'dismissed');
        assert.ok(get('scope').textContent.includes(inventory.scope || ''));
    }
    assert.equal(Boolean(get('refresh')), Boolean(asyncProvider),
        'Refresh control appears only in live mode, never in offline snapshots');
    assert.equal(Boolean(get('exportBtn')), Boolean(asyncProvider),
        'Export button appears only in live mode, never in offline snapshots');
    assert.equal(Boolean(get('redact')), Boolean(asyncProvider),
        'Redact toggle appears only in live mode, never in offline snapshots');
    assert.equal(Boolean(get('showAll')), Boolean(asyncProvider),
        'Show all toggle appears only in live mode, never in offline snapshots');
    const {labels} = inventory;
    if (asyncProvider) {
        get('filter').value = 'test$&';
        get('exportBtn').onclick();
        const dialog = root.all().find(n => n.tag === 'dialog');
        assert.ok(dialog.open && get(dialog['aria-labelledby']));
        assert.ok(dialog.all().some(n => n.textContent === 'Filtered test$&'));
        const [system, tree, filter, redact, text, html, details, icons] = dialog.all().filter(n => n.tag === 'input');
        const [cancel, download] = dialog.all().filter(n => n.tag === 'button');
        assert.equal(get(dialog['aria-labelledby']).textContent, 'Export test');
        assert.ok(system.checked && tree.checked && text.checked && redact.checked && !icons.checked);
        assert.ok(details.disabled && icons.disabled);
        text.checked = false;
        html.checked = true;
        html.onchange();
        assert.ok(!details.checked && !details.disabled && !icons.disabled);
        icons.checked = details.checked = true;
        redact.checked = false;
        filter.checked = true;
        tree.checked = system.checked = false;
        tree.onchange();
        assert.ok(download.disabled && filter.disabled);
        system.checked = true;
        system.onchange();
        assert.equal(download.disabled, false);
        let options;
        provider.exportReport = async request => {
            options = request;
            return {status:'cancelled'};
        };
        await download.onclick();
        assert.equal(options.query, '');
        assert.equal(options.includeIcons, false);
        assert.ok(details.disabled && icons.disabled && !options.detailed && options.format === 'html');
        tree.checked = true;
        tree.onchange();
        await download.onclick();
        assert.ok(options.detailed && options.includeTree && options.format === 'html');
        assert.equal(get('export-status').textContent, inventory.exportDialog.exportCancelled);
        assert.equal(get('export-status').role, 'status');
        assert.ok(!get('export-status').hidden);
        cancel.onclick();
        assert.ok(!dialog.open && get('exportBtn').focused);
        get('exportBtn').onclick();
        assert.ok(text.checked && redact.checked && !html.checked && !details.checked && !icons.checked && !filter.checked);
        assert.equal(get('export-status').textContent, '');
        get('exportBtn').focused = false;
        let prevented = false;
        dialog.cancel({preventDefault() { prevented = true; }});
        assert.ok(prevented && !dialog.open && get('exportBtn').focused);
        get('filter').value = '';
        const changing = get('redact').onchange();
        window.beforeprint();
        for (const id of ['tree', 'detail', 'report'])
            assert.equal(get(id).children.length, 0, 'Clear old content while changing redaction');
        await changing;
    }
    const computer = inventory.rows.find(row => row.depth === 0 && row.kind === 'computer');
    if (computer) {
        const label = get('tree').firstElementChild;
        assert.equal(label.tag, computer.id ? 'a' : 'span', 'Computer is outside collapsible branches');
        if (computer.id) assert.equal(label.href, '#devices/pc/0');
        const branches = get('tree').all().filter(node => node.className === 'disclosure');
        for (const open of [true, false]) {
            get(open ? 'expand' : 'collapse').onclick();
            assert.ok(branches.every(branch => branch['aria-expanded'] === String(open)));
            assert.equal(label.open, undefined);
        }
    }
    if (checkNested) {
        const link = id => get('tree').all().find(n => n.href === '#devices/' + id + '/0');
        const parent = link('d01'), child = link('d02');
        const toggle = parent.parentElement.firstElementChild;
        assert.equal(toggle.tag, 'button');
        assert.equal(toggle['aria-expanded'], 'false');
        get('filter').value = 'Fixture parent 987';
        get('filter').oninput();
        assert.ok(!parent.hidden && child.hidden, 'Parent match must not include its descendants');
        get('filter').value = 'Fixture child 987';
        get('filter').oninput();
        assert.ok(!parent.hidden && !child.hidden && toggle['aria-expanded'] === 'true',
            'A child match reveals the complete ancestor chain');
        get('filter').value = '';
        get('filter').oninput();
        assert.equal(toggle['aria-expanded'], 'false');
        location.hash = '#devices/d02/0';
        await window.hashchange();
        assert.equal(toggle['aria-expanded'], 'true');
        assert.equal(child['aria-current'], 'page');
        assert.equal(parent['aria-current'], undefined);
    }
    const deviceIds = Object.keys(devices || {});
    const id = deviceIds[0] || (inventory.system ? 'pc' : null);
    assert.ok(id, 'Snapshot must contain at least one selectable node');
    location.hash = '#devices/' + id + '/0';
    await window.hashchange();
    const tab = get('tab0');
    assert.ok(tab, 'Device renders');
    if (get('tab1')) {
        tab.onkeydown({key:'ArrowRight', preventDefault() {}});
        assert.equal(location.hash, 'devices/' + id + '/1');
        location.hash = '#' + location.hash;
        await window.hashchange();
        assert.equal(get('tab1')['aria-selected'], true);
    }
    if (asyncProvider && deviceIds.length >= 500) {
        const collect = provider.collectAll;
        const detail = get('detail');
        detail.scrollTop = 73;
        const selected = get('tab1') ? 'tab1' : 'tab0';
        provider.collectAll = (_, register) => new Promise(resolve => {
            register(() => resolve({status:'cancelled'}));
        });
        const printing = get('print').onclick();
        detail.all().find(n => n.tag === 'button').onclick();
        await printing;
        assert.equal(get(selected)['aria-selected'], true);
        assert.equal(detail.scrollTop, 73);
        provider.collectAll = async () => ({status:'cancelled'});
        await get('print').onclick();
        assert.equal(get(selected)['aria-selected'], true);
        assert.equal(detail.scrollTop, 73);
        provider.collectAll = collect;
    }
    if (deviceIds.length >= 500) {
        get('filter').value = 'first query';
        get('filter').oninput();
        get('filter').value = 'second query';
        get('filter').oninput();
        assert.equal(timers.size, 1, 'Coalesce rapid input for large trees');
    }
    get('filter').value = 'no-such-device-123456789';
    applyFilter();
    assert.equal(get('empty').hidden, false);
    if (get('tab1')) assert.equal(get('tab1')['aria-selected'], true);
    const idsSet = new Set(inventory.rows.map(row => row.id).filter(Boolean));
    if (inventory.system) idsSet.add('pc');
    const count = idsSet.size;
    window.print = () => {
        window.beforeprint();
        assert.equal(get('report').children.filter(n => n.tag === 'article').length, count);
        window.afterprint();
    };
    await get('print').onclick();
    assert.equal(get('report').children.length, 0);
    location.hash = '#document/' + id + '/' + (get('tab1') ? 1 : 0);
    await window.hashchange();
    assert.equal(get('report').children.filter(n => n.tag === 'article').length, count);
    const report = get('report').all();
    for (const element of report) {
        if (element.tag === 'th') assert.equal(element.scope, 'col');
        if (element.tag === 'caption') assert.equal(element.parentElement.firstElementChild, element);
        if (['scroll','preformatted'].includes(element.className)) assert.equal(element.tabIndex, 0);
    }
    const warnings = report.filter(e => e.className === 'notice print-only');
    assert.equal(warnings.length, !asyncProvider && data.failed > 0 && data.deviceTotal > 0 ? 1 : 0);
    if (checkNested) {
        const cell = report.find(n => n.tag === 'dd' && n.textContent === 'Captionless fixture');
        assert.equal(cell.parentElement.className, 'single');
        assert.equal(cell.parentElement.children.length, 1);
    }
    const output = report.filter(e => e.className !== 'notice print-only').map(e => [e.tag, e.textContent]);
    assert.ok(!output.some(([tag]) => tag === 'script'));
    assert.ok(!output.some(([,text]) => text === labels.unsupported));
    assert.equal(context.isPureHex('0x8086'), true);
    assert.equal(context.isPureHex('00000000FE000000 – 00000000FE00FFFF'), true);
    assert.equal(context.isPureHex('3000 – 30FF'), true);
    assert.equal(context.isPureHex('Flags: 0x00040200'), false);
    assert.equal(context.isPureHex('2026'), false);
    if (deviceIds.length) {
        for (const [reply,expected] of [[null,labels.missing], [{version:9},labels.unsupported],
            [{version:1,id,revision:'old'},labels.stale],
            [{...devices[id],pages:[{mode:'Invalid',items:[]}]},labels.unsupported]]) {
            const source = context.reports({inventory, device:() => asyncProvider ? Promise.resolve(reply) : reply});
            assert.equal((await source.load(id))[0].notice, expected);
        }
        if (asyncProvider) {
            // Transient async failures must not be cached permanently.
            let attempt = 0;
            const retryable = context.reports({
                inventory,
                device: async () => (++attempt === 1 ? null : devices[id])
            });
            assert.equal((await retryable.load(id))[0].notice, labels.missing);
            assert.equal(retryable.ready(id), false);
            assert.equal((await retryable.load(id))[0].title, devices[id].pages[0].title);
            assert.equal(retryable.ready(id), true);
        }
    }
    assert.throws(() => context.reports({inventory:{...inventory, version:2}}));
    return output;
}

(async () => {
    // Simulate cancellation after a successful HTTP response but before the
    // browser finishes reading its body. No download may be offered afterwards.
    let cancelDownload;
    const live = {fetch: async url => {
        if (url === '/api/export')
            return {json: async () => ({status:'complete', job:'test'})};
        if (url.endsWith('/cancel')) return {};
        assert.equal(url, '/api/export/test/file');
        return {ok:true, blob:async () => { cancelDownload(); return {}; }};
    }};
    vm.runInNewContext(read('live.js').split('(async function bootLiveBrowser')[0], live);
    const transport = live.createLiveProvider('token', snapshot.inventory);
    const outcome = await transport.exportReport({}, () => {}, fn => { cancelDownload = fn; });
    assert.equal(outcome.status, 'cancelled');
    if (snapshot.inventory.overview) {
        await run(snapshot, false);
        console.log('HTML overview checks passed');
        return;
    }
    for (const [system, tree] of [[true, false], [false, true], [true, true]]) {
        if (system && !snapshot.system) continue;
        const rows = tree ? snapshot.inventory.rows.map(({id, ...row}) =>
            system && id === 'pc' ? {...row, id} : row) : [];
        const inventory = {...snapshot.inventory, rows, overview:true, includeTree:tree, system};
        await run({inventory, system:system ? snapshot.system : undefined}, false);
    }
    const output = await run(snapshot, false);
    assert.deepEqual(await run(snapshot, true), output);
    if (inputPath.endsWith('snapshot.json')
        || rawInput.includes('\\u003c/ScRiPt>') || rawInput.includes('</ScRiPt>')) {
        assert.ok(output.some(([tag]) => tag === 'table'));
        assert.ok(output.some(([,text]) => String(text).includes('</ScRiPt>')), 'Literal text survives rendering');
    }
    const modes = new Set(Object.values(snapshot.devices || {}).flatMap(d => (d.pages || []).map(p => p.mode)));
    if (inputPath.endsWith('snapshot.json')) {
        assert.equal(modes.size, 5);
        const nested = JSON.parse(JSON.stringify(snapshot));
        nested.inventory.rows = [
            {id:'pc', name:'Computer', depth:0, kind:'computer'},
            {id:'d01', name:'Fixture parent 987', depth:1, kind:'device'},
            {id:'d02', name:'Fixture child 987', depth:2, kind:'device'}
        ];
        nested.system.pages[0].items[0].items.push({fields:[['', 'Captionless fixture']]});
        nested.failed = 1;
        nested.deviceTotal = 2;
        nested.devices = {d01:nested.devices.d01, d02:nested.devices.d02};
        await run(nested, false, true);
    }
    const first = Object.values(snapshot.devices || {})[0];
    if (first) {
        const large = JSON.parse(JSON.stringify(snapshot));
        large.inventory.rows = [{id:'pc',name:'Computer',depth:0}];
        large.devices = {};
        for (let i = 1; i <= 1500; ++i) {
            const id = 'd' + i;
            large.inventory.rows.push({id, name:'Ω </script>', depth:1});
            large.devices[id] = {...first, id, pages:first.pages.slice(0, 2)};
        }
        large.inventory.rows.push({...large.inventory.rows[1]});
        await run(large, true);
    }
    console.log('Browser provider checks passed');
})().catch(error => { console.error(error); process.exitCode = 1; });
