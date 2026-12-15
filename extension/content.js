(() => {
  if (window.__opendmContentLoaded) return;
  window.__opendmContentLoaded = true;

  let wrapEl = null;
  let btnEl = null;
  let menuEl = null;
  let currentItems = [];
  let menuOpen = false;
  let dismissedForUrl = "";
  let lastPageUrl = window.location.href;
  let lastDomSig = "";
  let posRaf = 0;

  const IS_VI = /^vi\b/i.test(navigator.language || "");

  function t(en, vi) {
    return IS_VI ? vi : en;
  }

  window.addEventListener("keydown", (e) => {
    if (e.altKey) {
      chrome.runtime.sendMessage({ type: "opendm_alt_bypass" }).catch(() => {});
    }
  });

  function formatSize(bytes) {
    if (!bytes || bytes <= 0) return "";
    if (bytes >= 1024 * 1024 * 1024) return `${(bytes / (1024 * 1024 * 1024)).toFixed(2)} GB`;
    if (bytes >= 1024 * 1024) return `${(bytes / (1024 * 1024)).toFixed(1)} MB`;
    return `${Math.max(1, Math.round(bytes / 1024))} KB`;
  }

  function findPrimaryVideoElement() {
    const videos = Array.from(document.querySelectorAll("video"));
    let best = null;
    let bestArea = 0;
    for (const v of videos) {
      const r = v.getBoundingClientRect();
      if (r.width < 220 || r.height < 120) continue;
      if (r.bottom < 0 || r.top > window.innerHeight || r.right < 0 || r.left > window.innerWidth) continue;
      const area = r.width * r.height;
      if (area > bestArea) {
        bestArea = area;
        best = v;
      }
    }
    return best;
  }

  function createDownloadSvg() {
    const ns = "http://www.w3.org/2000/svg";
    const svg = document.createElementNS(ns, "svg");
    svg.setAttribute("width", "14");
    svg.setAttribute("height", "14");
    svg.setAttribute("viewBox", "0 0 16 16");
    svg.setAttribute("fill", "none");
    svg.style.flexShrink = "0";
    const path = document.createElementNS(ns, "path");
    path.setAttribute("d", "M8 2v7.5m0 0L4.8 6.3M8 9.5l3.2-3.2M3 12.5h10");
    path.setAttribute("stroke", "#ffffff");
    path.setAttribute("stroke-width", "1.8");
    path.setAttribute("stroke-linecap", "round");
    path.setAttribute("stroke-linejoin", "round");
    svg.appendChild(path);
    return svg;
  }

  function positionPill() {
    posRaf = 0;
    if (!wrapEl || wrapEl.style.display === "none") return;
    const vid = findPrimaryVideoElement();
    if (vid) {
      const vr = vid.getBoundingClientRect();
      const wrapRect = wrapEl.getBoundingClientRect();
      const w = wrapRect.width || 190;
      const h = wrapRect.height || 34;
      const top = Math.max(10, Math.min(window.innerHeight - h - 10, Math.round(vr.top + 10)));
      const left = Math.max(10, Math.min(window.innerWidth - w - 10, Math.round(vr.right - w - 12)));
      wrapEl.style.top = `${top}px`;
      wrapEl.style.left = `${left}px`;
      wrapEl.style.right = "auto";
      wrapEl.style.bottom = "auto";
    } else {
      wrapEl.style.top = "auto";
      wrapEl.style.left = "auto";
      wrapEl.style.right = "20px";
      wrapEl.style.bottom = "20px";
    }
  }

  function schedulePosition() {
    if (!posRaf) {
      posRaf = window.requestAnimationFrame(positionPill);
    }
  }

  function ensurePillUI() {
    if (wrapEl) return;
    const reduceTransparency =
      typeof window.matchMedia === "function" &&
      window.matchMedia("(prefers-reduced-transparency: reduce)").matches;

    wrapEl = document.createElement("div");
    wrapEl.id = "opendm-media-pill-wrap";
    Object.assign(wrapEl.style, {
      position: "fixed",
      zIndex: "2147483647",
      display: "none",
      flexDirection: "column",
      alignItems: "flex-end",
      gap: "6px",
      fontFamily: '"Segoe UI", Tahoma, sans-serif'
    });

    const pillBar = document.createElement("div");
    Object.assign(pillBar.style, {
      display: "inline-flex",
      alignItems: "center",
      borderRadius: "999px",
      background: reduceTransparency
        ? "#14569A"
        : "linear-gradient(135deg, rgba(27, 110, 194, 0.94), rgba(18, 78, 140, 0.96))",
      backdropFilter: reduceTransparency ? "none" : "blur(14px) saturate(165%)",
      WebkitBackdropFilter: reduceTransparency ? "none" : "blur(14px) saturate(165%)",
      border: "1px solid rgba(255, 255, 255, 0.45)",
      boxShadow: "0 8px 24px rgba(10, 26, 46, 0.38), inset 0 1px 0 rgba(255, 255, 255, 0.45)",
      overflow: "hidden",
      userSelect: "none"
    });

    btnEl = document.createElement("button");
    btnEl.type = "button";
    btnEl.id = "opendm-media-pill";
    Object.assign(btnEl.style, {
      display: "inline-flex",
      alignItems: "center",
      gap: "7px",
      background: "transparent",
      border: "none",
      color: "#ffffff",
      fontFamily: "inherit",
      fontSize: "12.5px",
      fontWeight: "600",
      lineHeight: "1",
      padding: "8px 11px 8px 13px",
      cursor: "pointer",
      whiteSpace: "nowrap"
    });
    btnEl.addEventListener("click", (e) => {
      e.stopPropagation();
      menuOpen = !menuOpen;
      renderDropdown();
    });

    const sep = document.createElement("span");
    Object.assign(sep.style, {
      width: "1px",
      height: "16px",
      background: "rgba(255, 255, 255, 0.28)"
    });

    const closeBtn = document.createElement("button");
    closeBtn.type = "button";
    closeBtn.textContent = "×";
    closeBtn.title = t("Hide on this page", "Ẩn trên trang này");
    Object.assign(closeBtn.style, {
      background: "transparent",
      border: "none",
      color: "rgba(255, 255, 255, 0.88)",
      fontFamily: "inherit",
      fontSize: "15px",
      lineHeight: "1",
      padding: "7px 10px 8px 8px",
      cursor: "pointer"
    });
    closeBtn.addEventListener("click", (e) => {
      e.stopPropagation();
      dismissedForUrl = window.location.href;
      menuOpen = false;
      wrapEl.style.display = "none";
    });

    pillBar.appendChild(btnEl);
    pillBar.appendChild(sep);
    pillBar.appendChild(closeBtn);

    menuEl = document.createElement("div");
    menuEl.id = "opendm-media-dropdown";
    Object.assign(menuEl.style, {
      display: "none",
      minWidth: "256px",
      maxWidth: "330px",
      maxHeight: "260px",
      overflowY: "auto",
      borderRadius: "10px",
      padding: "6px",
      background: reduceTransparency ? "#141D29" : "rgba(20, 29, 41, 0.94)",
      backdropFilter: reduceTransparency ? "none" : "blur(16px) saturate(160%)",
      WebkitBackdropFilter: reduceTransparency ? "none" : "blur(16px) saturate(160%)",
      border: "1px solid rgba(96, 165, 250, 0.36)",
      boxShadow: "0 12px 32px rgba(0, 0, 0, 0.45), inset 0 1px 0 rgba(255, 255, 255, 0.16)",
      color: "#EAEFF5",
      fontSize: "12px"
    });

    wrapEl.appendChild(pillBar);
    wrapEl.appendChild(menuEl);
    document.documentElement.appendChild(wrapEl);

    document.addEventListener("click", (e) => {
      if (menuOpen && wrapEl && !wrapEl.contains(e.target)) {
        menuOpen = false;
        renderDropdown();
      }
    });
    window.addEventListener("scroll", schedulePosition, { passive: true });
    window.addEventListener("resize", schedulePosition, { passive: true });
  }

  function isSupportedVideoSite(pageUrl) {
    let u;
    try { u = new URL(pageUrl); } catch (_) { return false; }
    if (u.protocol !== "http:" && u.protocol !== "https:") return false;
    const h = u.hostname.toLowerCase();
    const p = u.pathname.toLowerCase();
    const match = (d) => h === d || h.endsWith("." + d);
    if (match("youtube.com") || h === "youtu.be") {
      return h === "youtu.be" ? p.length > 1 : (p.startsWith("/watch") || p.startsWith("/shorts/") || p.startsWith("/live/"));
    }
    if (match("tiktok.com")) return p.length > 1;
    if (match("facebook.com") || h === "fb.watch") {
      return h === "fb.watch" || p.includes("/watch") || p.includes("/videos/") || p.includes("/reel/") || p.includes("/share/v/") || p.includes("/share/r/");
    }
    if (match("instagram.com")) return p.includes("/reel/") || p.includes("/reels/") || p.includes("/p/") || p.includes("/tv/");
    if (match("x.com") || match("twitter.com")) return p.includes("/status/");
    if (match("vimeo.com") || match("soundcloud.com")) return p.length > 1;
    if (match("bilibili.com") || match("dailymotion.com") || h === "dai.ly") return p.includes("/video/") || h === "dai.ly";
    if (match("twitch.tv")) return p.includes("/videos/") || p.includes("/clip/") || h === "clips.twitch.tv";
    if (match("reddit.com") || h === "v.redd.it") return h === "v.redd.it" || p.includes("/comments/");
    return false;
  }

  function localVideoPresets(pageUrl) {
    return [
      { key: "preset:best",      url: pageUrl, kind: "Video", label: t("Best Quality Video (MP4)", "Video Chất lượng cao nhất (MP4)"), mediaFormat: "best",      isMediaPage: true, isHls: false, downloadable: true, size: 0 },
      { key: "preset:1080p",     url: pageUrl, kind: "Video", label: "Video 1080p Full HD (MP4)",  mediaFormat: "1080p",     isMediaPage: true, isHls: false, downloadable: true, size: 0 },
      { key: "preset:720p",      url: pageUrl, kind: "Video", label: "Video 720p HD (MP4)",        mediaFormat: "720p",      isMediaPage: true, isHls: false, downloadable: true, size: 0 },
      { key: "preset:480p",      url: pageUrl, kind: "Video", label: "Video 480p (MP4)",           mediaFormat: "480p",      isMediaPage: true, isHls: false, downloadable: true, size: 0 },
      { key: "preset:audio_m4a", url: pageUrl, kind: "Audio", label: t("Audio M4A (High Quality)", "Âm thanh M4A (Chất lượng cao)"), mediaFormat: "audio_m4a", isMediaPage: true, isHls: false, downloadable: true, size: 0 },
      { key: "preset:audio_mp3", url: pageUrl, kind: "Audio", label: t("Audio MP3 (320kbps)", "Âm thanh MP3 (320kbps)"), mediaFormat: "audio_mp3", isMediaPage: true, isHls: false, downloadable: true, size: 0 }
    ];
  }

  function renderDropdown() {
    if (!menuEl) return;
    if (!menuOpen || currentItems.length === 0) {
      menuEl.style.display = "none";
      return;
    }
    menuEl.innerHTML = "";
    const downloadable = currentItems.filter((x) => x.downloadable !== false);

    if (downloadable.length === 0) {
      const info = document.createElement("div");
      Object.assign(info.style, {
        padding: "8px 10px",
        color: "#FDE68A",
        lineHeight: "1.45"
      });
      info.textContent = t(
        "This video uses segmented SABR/MSE streaming without a direct MP4/HLS link.",
        "Video này đang phát qua luồng SABR/MSE phân mảnh."
      );
      menuEl.appendChild(info);
      menuEl.style.display = "block";
      return;
    }

    const presets = downloadable.filter((x) => x.isMediaPage);
    const captured = downloadable.filter((x) => !x.isMediaPage).reverse();
    const ordered = [...presets, ...captured];

    for (const item of ordered) {
      const row = document.createElement("button");
      row.type = "button";
      Object.assign(row.style, {
        width: "100%",
        display: "flex",
        alignItems: "center",
        justifyContent: "space-between",
        gap: "10px",
        textAlign: "left",
        background: "rgba(255, 255, 255, 0.04)",
        border: "1px solid rgba(255, 255, 255, 0.08)",
        borderRadius: "7px",
        padding: "7px 9px",
        marginBottom: "4px",
        color: "#EFF6FF",
        fontFamily: "inherit",
        fontSize: "12px",
        cursor: "pointer"
      });
      row.addEventListener("mouseenter", () => {
        row.style.background = "rgba(37, 99, 235, 0.28)";
        row.style.borderColor = "rgba(96, 165, 250, 0.55)";
      });
      row.addEventListener("mouseleave", () => {
        row.style.background = "rgba(255, 255, 255, 0.04)";
        row.style.borderColor = "rgba(255, 255, 255, 0.08)";
      });

      const left = document.createElement("span");
      left.style.fontWeight = "600";
      left.textContent = item.label || item.kind || "Media";

      const right = document.createElement("span");
      right.style.color = "#93C5FD";
      right.style.fontSize = "11px";
      right.textContent = formatSize(item.size) || (item.isHls ? "HLS" : (item.isMediaPage ? t("1-Click", "Tải ngay") : t("Download", "Tải")));

      row.appendChild(left);
      row.appendChild(right);
      row.addEventListener("click", (e) => {
        e.stopPropagation();
        menuOpen = false;
        renderDropdown();
        chrome.runtime.sendMessage({
          type: "opendm_send_download",
          url: item.isMediaPage ? window.location.href : item.url,
          isHls: item.isHls,
          hlsVariantIndex: typeof item.hlsVariantIndex === "number" ? item.hlsVariantIndex : -1,
          isMediaPage: Boolean(item.isMediaPage),
          mediaFormat: item.mediaFormat || "",
          contentType: item.contentType || "",
          title: document.title || "",
          referer: window.location.href
        });
      });
      menuEl.appendChild(row);
    }

    const host = (window.location.hostname || "").toLowerCase();
    if (host) {
      const hideBtn = document.createElement("button");
      hideBtn.type = "button";
      hideBtn.textContent = t(`Hide panel on ${host}`, `Ẩn nút nổi trên ${host}`);
      Object.assign(hideBtn.style, {
        width: "100%",
        textAlign: "center",
        background: "transparent",
        border: "none",
        borderTop: "1px solid rgba(255, 255, 255, 0.12)",
        padding: "6px 8px 3px 8px",
        marginTop: "4px",
        color: "#93C5FD",
        opacity: "0.85",
        fontFamily: "inherit",
        fontSize: "11px",
        cursor: "pointer"
      });
      hideBtn.addEventListener("click", async (e) => {
        e.stopPropagation();
        menuOpen = false;
        const data = await chrome.storage.local.get({ hiddenPanelHosts: [] });
        const list = Array.isArray(data.hiddenPanelHosts) ? data.hiddenPanelHosts : [];
        if (!list.includes(host)) {
          list.push(host);
          await chrome.storage.local.set({ hiddenPanelHosts: list });
        }
        if (wrapEl) wrapEl.style.display = "none";
      });
      menuEl.appendChild(hideBtn);
    }
    menuEl.style.display = "block";
  }

  async function renderPill(items) {
    let resolved = Array.isArray(items) ? items : [];
    if (isSupportedVideoSite(window.location.href)) {
      const hasMediaPresets = resolved.some((x) => x.isMediaPage);
      const nonSabrDirect = resolved.filter((x) => x.downloadable !== false && !x.isMediaPage);
      resolved = hasMediaPresets
        ? [...resolved.filter((x) => x.isMediaPage), ...nonSabrDirect]
        : [...localVideoPresets(window.location.href), ...nonSabrDirect];
    }
    currentItems = resolved;
    const host = (window.location.hostname || "").toLowerCase();
    const stored = await chrome.storage.local.get({ showFloatingButton: true, hiddenPanelHosts: [] });
    const hiddenHosts = Array.isArray(stored.hiddenPanelHosts) ? stored.hiddenPanelHosts : [];
    if (!stored.showFloatingButton || hiddenHosts.includes(host) || currentItems.length === 0 || dismissedForUrl === window.location.href) {
      if (wrapEl) {
        menuOpen = false;
        wrapEl.style.display = "none";
      }
      return;
    }

    ensurePillUI();
    const downloadable = currentItems.filter((x) => x.downloadable !== false);
    btnEl.innerHTML = "";
    btnEl.appendChild(createDownloadSvg());

    const txt = document.createElement("span");
    if (downloadable.length > 0) {
      txt.textContent = t(
        `Download with OpenDM (${downloadable.length}) ▾`,
        `Tải bằng OpenDM (${downloadable.length}) ▾`
      );
    } else {
      txt.textContent = t("OpenDM (SABR/MSE) ▾", "OpenDM (SABR/MSE) ▾");
    }
    btnEl.appendChild(txt);
    btnEl.setAttribute("aria-label", txt.textContent);

    wrapEl.style.display = "inline-flex";
    renderDropdown();
    schedulePosition();
  }

  function scanDomMedia() {
    if (window.location.href !== lastPageUrl) {
      lastPageUrl = window.location.href;
      dismissedForUrl = "";
      lastDomSig = "";
      menuOpen = false;
    }

    const directUrls = new Set();
    let hasActiveBlobVideo = false;
    const mediaEls = document.querySelectorAll("video, audio, source");
    for (const el of mediaEls) {
      const src = el.currentSrc || el.src || el.getAttribute("src") || "";
      if (src.startsWith("http://") || src.startsWith("https://")) {
        directUrls.add(src);
      } else if (el.tagName === "VIDEO" && src.startsWith("blob:")) {
        const r = el.getBoundingClientRect();
        if (r.width >= 200 && r.height >= 100) {
          hasActiveBlobVideo = true;
        }
      }
    }

    const sig = `${lastPageUrl}|${Array.from(directUrls).join(",")}|${hasActiveBlobVideo}`;
    if (sig !== lastDomSig) {
      lastDomSig = sig;
      if (isSupportedVideoSite(window.location.href)) {
        renderPill(currentItems);
      }
      if (directUrls.size > 0 || hasActiveBlobVideo) {
        chrome.runtime.sendMessage({
          type: "opendm_report_dom_media",
          urls: Array.from(directUrls),
          hasActiveBlobVideo,
          pageUrl: window.location.href
        }, (resp) => {
          if (!chrome.runtime.lastError && resp && Array.isArray(resp.items)) {
            renderPill(resp.items);
          }
        });
      }
    }
    schedulePosition();
  }

  function pullCurrentMedia() {
    chrome.runtime.sendMessage({ type: "opendm_get_active_media" }, (resp) => {
      if (!chrome.runtime.lastError && resp && Array.isArray(resp.items)) {
        renderPill(resp.items);
      }
    });
  }

  chrome.runtime.onMessage.addListener((msg, _sender, sendResponse) => {
    if (!msg) return;
    if (msg.type === "opendm_media_update") {
      renderPill(msg.items || []);
    } else if (msg.type === "opendm_media_count") {
      pullCurrentMedia();
    } else if (msg.type === "opendm_collect_links") {
      const seen = new Set();
      document.querySelectorAll("a[href]").forEach((a) => {
        if (a.href && (a.href.startsWith("http://") || a.href.startsWith("https://"))) {
          seen.add(a.href);
        }
      });
      sendResponse({ urls: Array.from(seen) });
    }
  });

  chrome.storage.onChanged.addListener((changes) => {
    if (changes.showFloatingButton || changes.hiddenPanelHosts) {
      renderPill(currentItems);
    }
  });

  window.addEventListener("yt-navigate-finish", () => {
    lastDomSig = "";
    setTimeout(() => {
      scanDomMedia();
      pullCurrentMedia();
    }, 350);
  });
  window.addEventListener("popstate", () => {
    lastDomSig = "";
    setTimeout(() => {
      scanDomMedia();
      pullCurrentMedia();
    }, 300);
  });

  window.setInterval(() => {
    if (!document.hidden) {
      scanDomMedia();
    }
  }, 1500);

  pullCurrentMedia();
  scanDomMedia();
})();
