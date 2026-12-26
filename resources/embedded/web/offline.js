try { startBrowser(embedded(JSON.parse(document.getElementById("snapshot").textContent))); }
catch (error) { showError("Unsupported or invalid hardware report"); }
