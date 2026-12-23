// Optional Node regression check. No package installation or browser required.
'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const read = name => fs.readFileSync(__dirname + '/../../resources/embedded/web/' + name, 'utf8');
const scripts = new vm.Script(read('provider.js') + '\n' + read('browser.js'));
const snapshot = JSON.parse(fs.readFileSync(process.argv[2] || __dirname + '/snapshot.json', 'utf8'));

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
            else this.children.push(child);
        }
    }
    replaceChildren(...children) { this.children = []; this.append(...children); }
    setAttribute(key, value) { this[key] = value; }
    removeAttribute(key) { delete this[key]; }
    get firstElementChild() { return this.children[0]; }
    getClientRects() { return [1]; }
    matches() { return this.role === 'tab'; }
    scrollIntoView() {}
    all() { return [this, ...this.children.flatMap(c => c.all())]; }
    add(tag) { const e = new Element(tag); this.append(e); return e; }
    createTHead() { return this.add('thead'); }
    createTBody() { return this.add('tbody'); }
    insertRow() { return this.add('tr'); }
    insertCell() { return this.add('td'); }
}

async function run(data, asyncProvider) {
    const root = new Element('html');
    const ids = new Map();
    for (const [,id] of read('index.html').matchAll(/ id="(.*?)"/g))
        ids.set(id, root.add(id));
    const get = id => ids.get(id) || root.all().find(node => node.id === id);
    const document = {documentElement:root, activeElement:root, getElementById:get,
        createElement:tag => new Element(tag), createElementNS:(_,tag) => new Element(tag)};
    const window = {addEventListener(key, fn) { this[key] = fn; }};
    const location = {hash:''};
    const context = {document, location, window};
    scripts.runInNewContext(context);
    const {inventory, devices} = data;
    const provider = asyncProvider ? {inventory, system:async () => data.system,
        device:async id => devices[id]} : context.embedded(data);
    await context.startBrowser(provider);
    const {labels} = inventory;
    const id = Object.keys(devices)[0];
    location.hash = '#devices/' + id + '/0';
    await window.hashchange();
    const tab = get('tab0');
    assert.ok(tab, 'Device renders');
    tab.onkeydown({key:'ArrowRight', preventDefault() {}});
    assert.equal(location.hash, 'devices/' + id + '/1');
    location.hash = '#' + location.hash;
    await window.hashchange();
    assert.equal(get('tab1')['aria-selected'], true);
    get('filter').value = 'no-such-device-123456789';
    get('filter').oninput();
    assert.equal(get('empty').hidden, false);
    assert.equal(get('tab1')['aria-selected'], true);
    const count = new Set(inventory.rows.map(row => row.id).filter(Boolean)).size;
    window.print = () => {
        window.beforeprint();
        assert.equal(get('report').children.length, count);
        window.afterprint();
    };
    await get('print').onclick();
    assert.equal(get('report').children.length, 0);
    location.hash = '#document/' + id + '/1';
    await window.hashchange();
    assert.equal(get('report').children.length, count);
    const output = get('report').all().map(e => [e.tag, e.textContent]);
    assert.ok(!output.some(([tag]) => tag === 'script'));
    assert.ok(!output.some(([,text]) => text === labels.unsupported));
    for (const [reply,expected] of [[null,labels.missing], [{version:9},labels.unsupported],
        [{version:1,id,revision:'old'},labels.stale],
        [{...devices[id],pages:[{mode:'Invalid',items:[]}]},labels.unsupported]]) {
        const source = context.reports({inventory, device:() => asyncProvider ? Promise.resolve(reply) : reply});
        assert.equal((await source.load(id))[0].notice, expected);
    }
    assert.throws(() => context.reports({inventory:{...inventory, version:2}}));
    return output;
}

(async () => {
    const output = await run(snapshot, false);
    assert.deepEqual(await run(snapshot, true), output);
    assert.ok(output.some(([tag]) => tag === 'table'));
    assert.ok(output.some(([,text]) => String(text).includes('</ScRiPt>')), 'Literal text survives rendering');
    const modes = new Set(Object.values(snapshot.devices).flatMap(d => (d.pages || []).map(p => p.mode)));
    assert.equal(modes.size, 5);
    const large = JSON.parse(JSON.stringify(snapshot));
    const first = Object.values(large.devices)[0];
    large.inventory.rows = [{id:'pc',name:'Computer',depth:0}];
    large.devices = {};
    for (let i = 1; i <= 1500; ++i) {
        const id = 'd' + i;
        large.inventory.rows.push({id, name:'Ω </script>', depth:1});
        large.devices[id] = {...first, id, pages:first.pages.slice(0, 2)};
    }
    large.inventory.rows.push({...large.inventory.rows[1]});
    await run(large, true);
    console.log('Browser provider checks passed');
})().catch(error => { console.error(error); process.exitCode = 1; });
