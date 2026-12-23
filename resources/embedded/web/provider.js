'use strict';

// Inventory is the bootstrap response. A detail operation may return a
// response immediately or a promise. No DOM, transport or packaging here.
function embedded(snapshot) {
    return {
        inventory: snapshot.inventory,
        system: () => snapshot.system,
        device: id => snapshot.devices?.[id]
    };
}

function reports(provider) {
    const inventory = provider.inventory;
    const labels = inventory?.labels;
    if (inventory?.version !== 1 || inventory.id !== 'inventory' || !inventory.revision ||
        !Array.isArray(inventory.rows) || !labels)
        throw new Error('Unsupported report version or format');

    const cache = new Map();
    const pending = new Map();
    const failure = message => [{title:labels.missing, mode:'Report', items:[], notice:message}];
    function accept(id, response) {
        if (!response) return failure(labels.missing);
        if (response.version !== 1) return failure(labels.unsupported);
        if (response.id !== id || response.revision !== inventory.revision || response.error === 'stale')
            return failure(labels.stale);
        if (response.error) return failure(response.message || labels.missing);
        if (!Array.isArray(response.pages) || !response.pages.length) return failure(labels.missing);
        const modes = ['Report', 'Summary', 'Selector', 'Rows', 'Values'];
        if (response.pages.some(page => !modes.includes(page.mode) || !Array.isArray(page.items)))
            return failure(labels.unsupported);
        return response.pages;
    }
    function load(id) {
        if (cache.has(id)) return cache.get(id);
        if (pending.has(id)) return pending.get(id);
        const save = pages => {
            pending.delete(id);
            cache.set(id, pages);
            return pages;
        };
        try {
            const reply = id === 'pc' ? provider.system() : provider.device(id);
            if (!reply?.then) return save(accept(id, reply));
            const task = Promise.resolve(reply).then(data => accept(id, data))
                .catch(() => failure(labels.missing)).then(save);
            pending.set(id, task);
            return task;
        } catch {
            return save(failure(labels.missing));
        }
    }
    return {inventory, labels, load, ready:id => cache.has(id)};
}
