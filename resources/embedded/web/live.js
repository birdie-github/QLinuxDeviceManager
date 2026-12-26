'use strict';

// Live HTTP transport for the local loopback hardware browser.
// Never embedded into offline standalone HTML files.
function createLiveProvider(csrfToken, initialInventory) {
    let revision = initialInventory.revision;
    const headers = post => {
        const h = {'X-QLDM-Request': '1'};
        if (post) {
            h['X-QLDM-CSRF'] = csrfToken;
            h['Content-Type'] = 'application/json';
        }
        return h;
    };
    async function fetchJson(url, options = {}) {
        const res = await fetch(url, {
            credentials: 'same-origin',
            cache: 'no-store',
            ...options
        });
        if (res.status === 401) {
            location.reload();
            throw new Error('Authentication required');
        }
        return res.json();
    }
    const provider = {
        inventory: initialInventory,
        system: () => fetchJson('/api/system?revision=' + encodeURIComponent(revision), {
            headers: headers(false)
        }),
        device: id => fetchJson('/api/device/' + encodeURIComponent(id) + '?revision=' + encodeURIComponent(revision), {
            headers: headers(false)
        }),
        refresh: async () => {
            const next = await fetchJson('/api/refresh', {
                method: 'POST',
                headers: headers(true),
                body: '{}'
            });
            if (!next || next.error || !next.revision) throw new Error('Refresh failed');
            revision = next.revision;
            provider.inventory = next;
            return next;
        },
        setOptions: async opts => {
            const next = await fetchJson('/api/options', {
                method: 'POST',
                headers: headers(true),
                body: JSON.stringify(opts)
            });
            if (!next || next.error || !next.revision) throw new Error('Option update failed');
            revision = next.revision;
            provider.inventory = next;
            return next;
        },
        collectAll: async (onProgress, registerCancel) => {
            let cancelled = false;
            let jobId = null;
            registerCancel(() => {
                cancelled = true;
                if (jobId) {
                    fetch('/api/scope/' + encodeURIComponent(jobId) + '/cancel', {
                        method: 'POST',
                        credentials: 'same-origin',
                        cache: 'no-store',
                        headers: headers(true),
                        body: '{}'
                    }).catch(() => {});
                }
            });
            const started = await fetchJson('/api/scope', {
                method: 'POST',
                headers: headers(true),
                body: JSON.stringify({revision})
            });
            if (!started || started.error === 'stale') return {status: 'stale'};
            if (started.error) return {status: 'failed', message: started.message};
            jobId = started.job;
            if (cancelled) {
                fetch('/api/scope/' + encodeURIComponent(jobId) + '/cancel', {
                    method: 'POST',
                    credentials: 'same-origin',
                    cache: 'no-store',
                    headers: headers(true),
                    body: '{}'
                }).catch(() => {});
                return {status: 'cancelled'};
            }
            onProgress(started.completed || 0, started.total || 0, started.current || '');
            while (!cancelled) {
                if (started.status && started.status !== 'running') return started;
                await new Promise(resolve => setTimeout(resolve, 250));
                if (cancelled) return {status: 'cancelled'};
                const poll = await fetchJson('/api/scope/' + encodeURIComponent(jobId), {
                    headers: headers(false)
                });
                if (!poll) return {status: 'failed'};
                if (poll.status === 'running') {
                    onProgress(poll.completed || 0, poll.total || 0, poll.current || '');
                    continue;
                }
                return poll;
            }
            return {status: 'cancelled'};
        },
        exportReport: async (options, onProgress, registerCancel) => {
            let cancelled = false;
            let jobId = null;
            const cancelRemote = () => {
                if (!jobId) return;
                const id = jobId;
                jobId = null;
                fetch('/api/export/' + encodeURIComponent(id) + '/cancel', {
                    method: 'POST',
                    credentials: 'same-origin',
                    cache: 'no-store',
                    headers: headers(true),
                    body: '{}'
                }).catch(() => {});
            };
            registerCancel(() => {
                cancelled = true;
                cancelRemote();
            });
            const payload = {
                revision,
                format: options.format || 'text',
                detailed: options.detailed === true,
                includeSystem: options.includeSystem !== false,
                includeTree: options.includeTree !== false,
                redact: options.redact !== false,
                includeIcons: options.includeIcons !== false,
                query: typeof options.query === 'string' ? options.query.trim().slice(0, 256) : ''
            };
            const started = await fetchJson('/api/export', {
                method: 'POST',
                headers: headers(true),
                body: JSON.stringify(payload)
            });
            if (!started || started.error === 'stale' || started.status === 'stale')
                return {status: 'stale'};
            if (started.error || started.status === 'failed')
                return {status: 'failed', message: started.message};
            jobId = started.job;
            if (cancelled) {
                cancelRemote();
                return {status: 'cancelled'};
            }
            let current = started;
            if (current.status === 'running') {
                onProgress(current.completed || 0, current.total || 0, current.current || '');
                while (!cancelled) {
                    await new Promise(resolve => setTimeout(resolve, 250));
                    if (cancelled) return {status: 'cancelled'};
                    const poll = await fetchJson('/api/export/' + encodeURIComponent(jobId), {
                        headers: headers(false)
                    });
                    if (!poll) return {status: 'failed'};
                    if (poll.status === 'running') {
                        onProgress(poll.completed || 0, poll.total || 0, poll.current || '');
                        continue;
                    }
                    current = poll;
                    break;
                }
            }
            if (cancelled) return {status: 'cancelled'};
            if (current.status !== 'complete')
                return {status: current.status || 'failed', message: current.message};

            const fileRes = await fetch('/api/export/' + encodeURIComponent(jobId) + '/file', {
                credentials: 'same-origin',
                cache: 'no-store',
                headers: headers(false)
            });
            if (cancelled) return {status: 'cancelled'};
            if (fileRes.status === 401) {
                location.reload();
                throw new Error('Authentication required');
            }
            if (!fileRes.ok)
                return {status: 'failed'};
            const blob = await fileRes.blob();
            if (cancelled) return {status: 'cancelled'};
            return {
                status: 'complete',
                blob,
                filename: current.filename || 'hardware-report.html',
                failed: current.failed || 0,
                deviceTotal: current.deviceTotal || 0
            };
        }
    };
    return provider;
}

(async function bootLiveBrowser() {
    try {
        const meta = document.querySelector('meta[name="qldm-csrf"]');
        const csrf = meta ? meta.getAttribute('content') || '' : '';
        const res = await fetch('/api/inventory', {
            credentials: 'same-origin',
            cache: 'no-store',
            headers: {'X-QLDM-Request': '1'}
        });
        if (res.status === 401) {
            location.reload();
            return;
        }
        const inventory = await res.json();
        await startBrowser(createLiveProvider(csrf, inventory));
    } catch {
        showError('Unable to load live hardware inventory');
    }
})();
