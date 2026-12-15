document.addEventListener("DOMContentLoaded", async () => {
  const badge = document.getElementById("host-badge");
  const chkIntercept = document.getElementById("chk-intercept");
  const chkFloating = document.getElementById("chk-floating");
  const mediaList = document.getElementById("media-list");

  const stored = await chrome.storage.local.get({
    autoIntercept: true,
    showFloatingButton: true
  });
  chkIntercept.checked = Boolean(stored.autoIntercept);
  chkFloating.checked = Boolean(stored.showFloatingButton);

  chkIntercept.addEventListener("change", () => {
    chrome.storage.local.set({ autoIntercept: chkIntercept.checked });
  });
  chkFloating.addEventListener("change", () => {
    chrome.storage.local.set({ showFloatingButton: chkFloating.checked });
  });

  chrome.runtime.sendMessage({ type: "opendm_ping" }, (resp) => {
    if (resp && resp.ok) {
      badge.textContent = "Connected";
      badge.className = "badge badge-ok";
    } else {
      badge.textContent = "Host Offline";
      badge.className = "badge badge-warn";
      badge.title = (resp && resp.error) ? resp.error : "Run OpenDM Setup to register Native Host";
    }
  });

  const [tab] = await chrome.tabs.query({ active: true, currentWindow: true });
  if (!tab || typeof tab.id !== "number") return;

  chrome.runtime.sendMessage({ type: "opendm_get_tab_media", tabId: tab.id, tabUrl: tab.url || "" }, (resp) => {
    const rawItems = (resp && Array.isArray(resp.items)) ? resp.items : [];
    if (rawItems.length === 0) return;
    mediaList.innerHTML = "";

    const presets = rawItems.filter((x) => x.isMediaPage);
    const others = rawItems.filter((x) => !x.isMediaPage).reverse();
    const items = [...presets, ...others];

    for (const item of items) {
      const li = document.createElement("li");
      li.className = "media-item";

      const meta = document.createElement("div");
      meta.className = "media-meta";

      const kind = document.createElement("div");
      kind.className = item.downloadable === false ? "media-kind media-kind-warn" : "media-kind";
      const mb = item.size > 0 ? ` (${(item.size / (1024 * 1024)).toFixed(1)} MB)` : "";
      kind.textContent = `${item.label || item.kind}${mb}`;

      const urlDiv = document.createElement("div");
      urlDiv.className = "media-url";
      urlDiv.textContent = item.downloadable === false
        ? "Segmented SABR/MSE stream — no direct MP4/HLS URL exposed."
        : item.url;
      urlDiv.title = item.url;

      meta.appendChild(kind);
      meta.appendChild(urlDiv);
      li.appendChild(meta);

      if (item.downloadable !== false) {
        const btn = document.createElement("button");
        btn.className = "btn-dl";
        btn.textContent = "Download";
        btn.addEventListener("click", () => {
          chrome.runtime.sendMessage({
            type: "opendm_send_download",
            url: item.isMediaPage ? (tab.url || item.url) : item.url,
            isHls: item.isHls,
            hlsVariantIndex: typeof item.hlsVariantIndex === "number" ? item.hlsVariantIndex : -1,
            isMediaPage: Boolean(item.isMediaPage),
            mediaFormat: item.mediaFormat || "",
            contentType: item.contentType || "",
            title: tab.title || "",
            referer: tab.url || ""
          });
          window.close();
        });
        li.appendChild(btn);
      } else {
        const tag = document.createElement("span");
        tag.className = "badge badge-warn";
        tag.textContent = "MSE";
        li.appendChild(tag);
      }

      mediaList.appendChild(li);
    }
  });
});
