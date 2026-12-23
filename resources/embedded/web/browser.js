'use strict';

function offline(data) {
    return {
        inventory: () => data.tree,
        system: () => data.system,
        device: id => data.devices[id],
        scope: data.scope
    };
}

const provider = offline(JSON.parse(document.getElementById('snapshot').textContent));
const $ = id => document.getElementById(id);
function el(tag, text, className) {
    const node = document.createElement(tag);
    if (text !== undefined) node.textContent = text;
    if (className) node.className = className;
    return node;
}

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
function icon(key) {
    const svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
    const path = document.createElementNS(svg.namespaceURI, 'path');
    path.setAttribute('d', paths[key] || paths.chip);
    svg.setAttribute('viewBox', '0 0 24 24');
    svg.setAttribute('aria-hidden', 'true');
    svg.append(path);
    return svg;
}

function renderBlock(block, depth = 0) {
    if (block.notice) return el('p', block.notice, 'notice');
    if (block.empty) return el('p', block.empty);
    if (block.fields) {
        const list = el('dl');
        for (const [key, value] of block.fields) {
            const row = el('div');
            row.append(el('dt', key), el('dd', value));
            list.append(row);
        }
        return list;
    }
    if (block.headers) {
        const wrap = el('div', undefined, 'scroll');
        const table = el('table');
        const head = table.createTHead().insertRow();
        for (const name of block.headers) head.append(el('th', name));
        const body = table.createTBody();
        for (const cells of block.rows) {
            const row = body.insertRow();
            for (const text of cells) row.insertCell().textContent = text;
        }
        wrap.append(table);
        return wrap;
    }
    const group = el(depth ? 'div' : 'section');
    group.append(el(depth ? 'h4' : 'h3', block.title));
    for (const item of block.items) group.append(renderBlock(item, depth + 1));
    return group;
}

function pageBody(page, full) {
    const body = el('div');
    if (full) body.append(el('h2', page.title));
    for (const item of page.items) body.append(renderBlock(item));
    if (page.advanced) {
        const extra = renderBlock(page.advanced);
        if (!full) {
            const label = el('label');
            const toggle = el('input');
            toggle.type = 'checkbox';
            toggle.checked = advanced;
            extra.hidden = !advanced;
            toggle.onchange = () => {
                advanced = toggle.checked;
                extra.hidden = !advanced;
            };
            label.append(toggle, 'Show advanced properties');
            body.append(label);
        }
        body.append(extra);
    }
    return body;
}

const root = provider.inventory();
const nodes = new Map();
const links = new Map();
const groups = [];
function branch(node, parents) {
    const box = el('div');
    if (node.id) {
        nodes.set(node.id, {...node, parents});
        const link = el('a', undefined, 'node');
        link.href = '#devices/' + node.id + '/0';
        link.append(icon(node.icon), node.name);
        links.set(node.id, link);
        box.append(link);
    }
    for (const child of node.children || []) {
        if (child.id) {
            box.append(branch(child, [...parents, node.name]));
        } else {
            const group = el('details');
            const label = el('summary');
            label.append(icon(child.icon), child.name);
            group.open = !!child.open;
            groups.push(group);
            group.append(label, branch(child, [...parents, node.name]));
            box.append(group);
        }
    }
    return box;
}
$('tree').append(branch(root, []));
$('scope').textContent = provider.scope;
let savedExpansion;
function filterTree() {
    const query = $('filter').value.trim().toLocaleLowerCase();
    if (query && !savedExpansion) savedExpansion = groups.map(g => g.open);
    let count = 0;
    for (const [id, node] of nodes) {
        if (id === root.id) continue;
        const match = [...node.parents.slice(1), node.name].join(' ').toLocaleLowerCase().includes(query);
        links.get(id).hidden = !match;
        if (match) ++count;
    }
    groups.forEach((group, i) => {
        group.hidden = !group.querySelector('a:not([hidden])');
        if (query) group.open = !group.hidden;
        else if (savedExpansion) group.open = savedExpansion[i];
    });
    if (!query) savedExpansion = null;
    $('empty').hidden = count !== 0;
    $('count').textContent = count + (count === 1 ? ' device' : ' devices');
}
$('filter').oninput = filterTree;
filterTree();
$('expand').onclick = () => groups.forEach(group => group.open = true);
$('collapse').onclick = () => groups.forEach(group => group.open = false);

const pages = id => id === root.id ? provider.system() : provider.device(id);
function article(node) {
    const result = el('article');
    const heading = el('div', undefined, 'identity');
    const title = el('div');
    title.append(el('small', node.parents.join(' / ') || 'System Information'), el('h1', node.name));
    heading.append(icon(node.icon), title);
    result.append(heading);
    return result;
}

let advanced = false;
let selected;
let index;
let reading;
let detailScroll = 0;
function navigate(full, id, tab) {
    location.hash = [full ? 'document' : 'devices', id, tab].join('/');
}
function showDevice(node, items) {
    const result = article(node);
    const tabs = el('div', undefined, 'tabs');
    tabs.setAttribute('role', 'tablist');
    tabs.setAttribute('aria-label', 'Pages');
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
    const refocus = document.activeElement.matches('[role=tab]');
    $('detail').replaceChildren(result);
    $('detail').scrollTop = 0;
    if (refocus) tabs.children[index].focus();
}

function fillReport() {
    if ($('report').childElementCount) return;
    for (const [id, node] of nodes) {
        const result = article(node);
        result.id = 'record-' + id;
        for (const page of pages(id)) result.append(pageBody(page, true));
        $('report').append(result);
    }
}
function route() {
    const [mode, id, position] = location.hash.slice(1).split('/');
    const previous = selected;
    const previousTab = index;
    const wasReading = reading;
    reading = mode === 'document';
    selected = nodes.has(id) ? id : root.id;
    const items = pages(selected);
    index = Number(position);
    if (!Number.isInteger(index) || !items[index]) index = 0;
    $('browse').setAttribute('aria-pressed', !reading);
    $('read').setAttribute('aria-pressed', reading);
    if (!wasReading && reading) detailScroll = $('detail').scrollTop;
    $('workspace').hidden = reading;
    $('report').hidden = !reading;
    for (const link of links.values()) link.removeAttribute('aria-current');
    const link = links.get(selected);
    link.setAttribute('aria-current', 'page');
    if (reading) {
        $('detail').replaceChildren();
        fillReport();
        $('record-' + selected).scrollIntoView();
    } else {
        $('report').replaceChildren();
        showDevice(nodes.get(selected), items);
        if (wasReading && selected === previous && index === previousTab)
            $('detail').scrollTop = detailScroll;
        if (previous !== selected && !link.hidden && !link.getClientRects().length) {
            for (let parent = link.closest('details'); parent; parent = parent.parentElement.closest('details'))
                parent.open = true;
            link.scrollIntoView({block:'nearest'});
        }
    }
}
$('browse').onclick = () => navigate(false, selected, index);
$('read').onclick = () => navigate(true, selected, index);
$('print').onclick = () => window.print();
window.addEventListener('beforeprint', fillReport);
window.addEventListener('afterprint', () => {
    if (!reading) $('report').replaceChildren();
});
window.addEventListener('hashchange', route);
route();
