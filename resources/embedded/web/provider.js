'use strict';

// Inventory is the bootstrap response. A detail operation may return a
// response immediately or a promise. No DOM, transport or packaging here.
function embedded(snapshot) {
    return {
        inventory: snapshot.inventory,
        failed: snapshot.failed,
        deviceTotal: snapshot.deviceTotal,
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
        if (!response) return {ok:false, pages:failure(labels.missing)};
        if (response.version !== 1) return {ok:false, pages:failure(labels.unsupported)};
        if (response.id !== id || response.revision !== inventory.revision || response.error === 'stale')
            return {ok:false, pages:failure(labels.stale)};
        if (response.error) return {ok:false, pages:failure(response.message || labels.missing)};
        if (!Array.isArray(response.pages) || !response.pages.length)
            return {ok:false, pages:failure(labels.missing)};
        const modes = ['Report', 'Summary', 'Selector', 'Rows', 'Values'];
        if (response.pages.some(page => !modes.includes(page.mode) || !Array.isArray(page.items)))
            return {ok:false, pages:failure(labels.unsupported)};
        return {ok:true, pages:response.pages};
    }
    function prime(id, response) {
        const parsed = accept(id, response);
        cache.set(id, parsed.pages);
        return parsed.pages;
    }
    function load(id) {
        if (cache.has(id)) return cache.get(id);
        if (pending.has(id)) return pending.get(id);
        const finish = (parsed, cacheError) => {
            pending.delete(id);
            if (parsed.ok || cacheError) cache.set(id, parsed.pages);
            return parsed.pages;
        };
        try {
            const reply = id === 'pc' ? provider.system() : provider.device(id);
            if (!reply?.then) return finish(accept(id, reply), true);
            const task = Promise.resolve(reply)
                .then(data => accept(id, data))
                .catch(() => ({ok:false, pages:failure(labels.missing)}))
                .then(parsed => finish(parsed, false));
            pending.set(id, task);
            return task;
        } catch {
            return finish({ok:false, pages:failure(labels.missing)}, false);
        }
    }
    return {inventory, labels, load, prime, ready:id => cache.has(id)};
}
