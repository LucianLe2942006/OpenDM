const HOST_NAME = "com.opendm.host";

const DEFAULT_EXT_PREFS = {
  autoIntercept: true,
  showFloatingButton: true,
  interceptExtensions: [
    "3GP", "7Z", "AAC", "ACE", "AIF", "ARJ", "ASF", "AVI", "BIN", "BZ2",
    "DEB", "DMG", "DOC", "DOCX", "EXE", "FLAC", "FLV", "GZ", "IMG", "ISO",
    "LZH", "M4A", "M4V", "MKV", "MOV", "MP3", "MP4", "MPA", "MPE", "MPEG",
    "MPG", "MSI", "MSU", "OGG", "OGV", "PDF", "PPT", "PPTX", "QT", "RAR",
    "RM", "RMVB", "RPM", "SEA", "SIT", "SITX", "TAR", "TIF", "TIFF", "WAV",
    "WEBM", "WMA", "WMV", "XLS", "XLSX", "XZ", "Z", "ZIP"
  ]
};

const ITAG_LABELS = {
  "18": "MP4 360p",
  "22": "MP4 720p",
  "134": "MP4 360p (Video)",
  "135": "MP4 480p (Video)",
  "136": "MP4 720p (Video)",
  "137": "MP4 1080p (Video)",
  "139": "M4A Audio (48k)",
  "140": "M4A Audio (128k)",
  "141": "M4A Audio (256k)",
  "244": "WebM 480p (Video)",
  "247": "WebM 720p (Video)",
  "248": "WebM 1080p (Video)",
  "249": "Opus Audio (50k)",
  "250": "Opus Audio (70k)",
  "251": "Opus Audio (160k)",
  "271": "WebM 1440p (Video)",
  "298": "MP4 720p60 (Video)",
  "299": "MP4 1080p60 (Video)",
  "302": "WebM 720p60 (Video)",
  "303": "WebM 1080p60 (Video)",
  "313": "WebM 2160p (Video)",
  "397": "AV1 480p (Video)",
  "398": "AV1 720p (Video)",
  "399": "AV1 1080p (Video)",
  "401": "AV1 2160p (Video)"
};

// Map<tabId, Map<itemKey, MediaItem>>
const tabMedia = new Map();
const tabLoadPromises = new Map();
const tabUrls = new Map();
const probedHlsUrls = new Set();
let bypassUntilMs = 0;

let cachedHostSettings = {
  fetchedAt: 0,
  excludedSites: [],
  interceptPatterns: []
};

async function collectCookiesForUrl(url) {
  if (!url || !chrome.cookies || !chrome.cookies.getAll) return "";
  try {
    const list = await chrome.cookies.getAll({ url });
    if (!Array.isArray(list) || list.length === 0) return "";
    return list.map((c) => `${c.name}=${c.value}`).join("; ");
  } catch (_) {
    return "";
  }
}

function wildcardToRegex(pat) {
  const esc = pat.replace(/[.+^${}()|[\]\\]/g, "\\$&").replace(/\*/g, ".*").replace(/\?/g, ".");
  return new RegExp(`^${esc}$`, "i");
}

function hostMatchesPattern(host, pattern) {
  const h = (host || "").trim().toLowerCase();
  let p = (pattern || "").trim().toLowerCase();
  if (!h || !p) return false;
  p = p.replace(/^[a-z]+:\/\//, "").split(/[/?#]/)[0].replace(/:\d+$/, "");
  if (!p) return false;
  if (p.startsWith("*.")) {
    const bare = p.slice(2);
    return h === bare || h.endsWith("." + bare);
  }
  if (p.includes("*") || p.includes("?")) {
    return wildcardToRegex(p).test(h);
  }
  return h === p || h.endsWith("." + p);
}

function isUrlExcluded(url, excludedPatterns) {
  if (!url || !Array.isArray(excludedPatterns) || excludedPatterns.length === 0) return false;
  let host = "";
  try {
    host = new URL(url).hostname.toLowerCase();
  } catch (_) {
    return false;
  }
  return excludedPatterns.some((p) => hostMatchesPattern(host, p));
}

function extensionMatchesPatterns(ext, patterns) {
  if (!ext || !Array.isArray(patterns)) return false;
  const up = ext.toUpperCase();
  return patterns.some((p) => {
    if (!p) return false;
    if (p.includes("*") || p.includes("?")) return wildcardToRegex(p).test(up);
    return p === up;
  });
}

async function getSyncedHostSettings(force = false) {
  const now = Date.now();
  if (!force && now - cachedHostSettings.fetchedAt < 15000) {
    return cachedHostSettings;
  }
  try {
    const resp = await sendNative({ action: "get_settings" });
    if (resp && resp.ok) {
      const excl = String(resp.excluded_sites || "")
        .split(/\r?\n/)
        .map((s) => s.trim())
        .filter(Boolean);
      const exts = String(resp.intercepted_extensions || "")
        .trim()
        .split(/\s+/)
        .map((s) => s.trim().toUpperCase())
        .filter(Boolean);
      cachedHostSettings = {
        fetchedAt: now,
        excludedSites: excl,
        interceptPatterns: exts
      };
    }
  } catch (_) {}
  return cachedHostSettings;
}

function sessionKeyForTab(tabId) {
  return `tab_media_${tabId}`;
}

async function getPrefs() {
  const stored = await chrome.storage.local.get(DEFAULT_EXT_PREFS);
  return { ...DEFAULT_EXT_PREFS, ...stored };
}

function loadTabMediaMap(tabId) {
  if (typeof tabId !== "number" || tabId < 0) return Promise.resolve(new Map());
  if (tabMedia.has(tabId)) return Promise.resolve(tabMedia.get(tabId));
  if (tabLoadPromises.has(tabId)) return tabLoadPromises.get(tabId);
  const p = (async () => {
    const map = new Map();
    if (chrome.storage && chrome.storage.session) {
      try {
        const key = sessionKeyForTab(tabId);
        const data = await chrome.storage.session.get(key);
        const arr = Array.isArray(data[key]) ? data[key] : [];
        for (const item of arr) {
          if (item && (item.key || item.url)) {
            map.set(item.key || item.url, item);
          }
        }
      } catch (_) {}
    }
    tabMedia.set(tabId, map);
    tabLoadPromises.delete(tabId);
    return map;
  })();
  tabLoadPromises.set(tabId, p);
  return p;
}

async function saveTabMediaMap(tabId, map) {
  if (typeof tabId !== "number" || tabId < 0) return;
  if (chrome.storage && chrome.storage.session) {
    try {
      const key = sessionKeyForTab(tabId);
      if (!map || map.size === 0) {
        await chrome.storage.session.remove(key);
      } else {
        await chrome.storage.session.set({ [key]: Array.from(map.values()) });
      }
    } catch (_) {}
  }
}

async function clearTabMedia(tabId) {
  tabLoadPromises.delete(tabId);
  tabMedia.delete(tabId);
  if (chrome.storage && chrome.storage.session && typeof tabId === "number" && tabId >= 0) {
    try {
      await chrome.storage.session.remove(sessionKeyForTab(tabId));
    } catch (_) {}
  }
  if (typeof tabId === "number" && tabId >= 0) {
    chrome.tabs.sendMessage(tabId, { type: "opendm_media_update", items: [] }).catch(() => {});
  }
}

function sendNative(payload) {
  return new Promise((resolve) => {
    try {
      chrome.runtime.sendNativeMessage(HOST_NAME, payload, (resp) => {
        if (chrome.runtime.lastError) {
          resolve({ ok: false, error: chrome.runtime.lastError.message });
        } else {
          resolve(resp || { ok: false, error: "Empty response" });
        }
      });
    } catch (err) {
      resolve({ ok: false, error: String(err) });
    }
  });
}

function extFromUrlOrFilename(url, filename) {
  const target = (filename || url || "").split(/[?#]/)[0];
  const dot = target.lastIndexOf(".");
  if (dot < 0 || dot + 1 >= target.length) return "";
  return target.slice(dot + 1).toUpperCase();
}

function parseContentRangeTotal(headerValue) {
  if (!headerValue) return 0;
  // e.g. "bytes 0-65535/12345678"
  const m = String(headerValue).match(/\/(\d+)\s*$/);
  if (m) {
    const n = parseInt(m[1], 10);
    return Number.isFinite(n) && n > 0 ? n : 0;
  }
  return 0;
}

function inferExtensionFromItem(url, contentType, isHls, isMediaPage, mediaFormat) {
  if (isMediaPage) {
    if (mediaFormat === "audio_mp3") return "mp3";
    if (mediaFormat === "audio_m4a") return "m4a";
    return "mp4";
  }
  if (isHls) return "m3u8";
  const ct = (contentType || "").toLowerCase();
  if (ct.includes("mp4") || ct.includes("m4v")) return "mp4";
  if (ct.includes("webm")) return "webm";
  if (ct.includes("audio/mp4") || ct.includes("m4a")) return "m4a";
  if (ct.includes("mpeg") || ct.includes("mp3")) return "mp3";
  if (ct.includes("ogg") || ct.includes("opus")) return "ogg";
  if (ct.includes("matroska") || ct.includes("mkv")) return "mkv";
  const ext = extFromUrlOrFilename(url, "").toLowerCase();
  if (ext && /^[a-z0-9]{2,5}$/.test(ext)) return ext;
  return "mp4";
}

function sanitizeBaseFilename(title) {
  const clean = String(title || "video")
    .replace(/\s*-\s*YouTube\s*$/i, "")
    .replace(/[<>:"/\\|?*\x00-\x1f]/g, "_")
    .replace(/\s+/g, " ")
    .trim()
    .slice(0, 96);
  return clean || "media";
}

function buildDownloadFilename(explicitName, tabTitle, item) {
  if (explicitName && explicitName.trim()) return explicitName.trim();
  const base = sanitizeBaseFilename(tabTitle || "OpenDM_Media");
  const ext = inferExtensionFromItem(
    item && item.url,
    item && item.contentType,
    item && item.isHls,
    item && item.isMediaPage,
    item && item.mediaFormat
  );
  return `${base}.${ext}`;
}

function hostMatches(host, domain) {
  return host === domain || host.endsWith("." + domain);
}

function isSupportedVideoPage(pageUrl) {
  if (!pageUrl) return false;
  let u;
  try {
    u = new URL(pageUrl);
  } catch (_) {
    return false;
  }
  if (u.protocol !== "http:" && u.protocol !== "https:") return false;
  const host = u.hostname.toLowerCase();
  const path = u.pathname.toLowerCase();

  if (hostMatches(host, "youtube.com") || host === "youtu.be") {
    if (host === "youtu.be") return path.length > 1;
    return path.startsWith("/watch") || path.startsWith("/shorts/") || path.startsWith("/live/");
  }
  if (hostMatches(host, "tiktok.com")) return path.length > 1;
  if (hostMatches(host, "facebook.com") || host === "fb.watch") {
    return host === "fb.watch" || path.includes("/watch") || path.includes("/videos/") ||
           path.includes("/reel/") || path.includes("/share/v/") || path.includes("/share/r/");
  }
  if (hostMatches(host, "instagram.com")) {
    return path.includes("/reel/") || path.includes("/reels/") || path.includes("/p/") || path.includes("/tv/");
  }
  if (hostMatches(host, "x.com") || hostMatches(host, "twitter.com")) return path.includes("/status/");
  if (hostMatches(host, "vimeo.com")) return path.length > 1;
  if (hostMatches(host, "bilibili.com")) return path.includes("/video/");
  if (hostMatches(host, "dailymotion.com") || host === "dai.ly") return path.length > 1;
  if (hostMatches(host, "twitch.tv")) return path.includes("/videos/") || path.includes("/clip/") || host === "clips.twitch.tv";
  if (hostMatches(host, "soundcloud.com")) return path.length > 1;
  if (hostMatches(host, "reddit.com") || host === "v.redd.it") return host === "v.redd.it" || path.includes("/comments/");
  return false;
}

function buildVideoSitePresets(pageUrl) {
  return [
    { key: "preset:best",      url: pageUrl, kind: "Video", label: "Video (Best Quality MP4)",   mediaFormat: "best",      isMediaPage: true, isHls: false, downloadable: true, size: 0 },
    { key: "preset:1080p",     url: pageUrl, kind: "Video", label: "Video 1080p Full HD (MP4)",  mediaFormat: "1080p",     isMediaPage: true, isHls: false, downloadable: true, size: 0 },
    { key: "preset:720p",      url: pageUrl, kind: "Video", label: "Video 720p HD (MP4)",        mediaFormat: "720p",      isMediaPage: true, isHls: false, downloadable: true, size: 0 },
    { key: "preset:480p",      url: pageUrl, kind: "Video", label: "Video 480p (MP4)",           mediaFormat: "480p",      isMediaPage: true, isHls: false, downloadable: true, size: 0 },
    { key: "preset:audio_m4a", url: pageUrl, kind: "Audio", label: "Audio M4A (High Quality)",   mediaFormat: "audio_m4a", isMediaPage: true, isHls: false, downloadable: true, size: 0 },
    { key: "preset:audio_mp3", url: pageUrl, kind: "Audio", label: "Audio MP3 (320kbps)",        mediaFormat: "audio_mp3", isMediaPage: true, isHls: false, downloadable: true, size: 0 }
  ];
}

function mergeWithVideoPresets(pageUrl, rawItems) {
  const arr = Array.isArray(rawItems) ? rawItems : [];
  if (!isSupportedVideoPage(pageUrl)) return arr;
  const direct = arr.filter((x) => x.downloadable !== false && !x.isMediaPage);
  return [...buildVideoSitePresets(pageUrl), ...direct];
}

function formatReadableYoutubeLabel(mime, itag) {
  if (itag && ITAG_LABELS[itag]) return ITAG_LABELS[itag];
  const lower = (mime || "").toLowerCase();
  const baseType = lower.startsWith("audio/") ? "Audio" : "Video";
  if (lower.includes("webm")) return `WebM ${baseType}${itag ? ` #${itag}` : ""}`;
  if (lower.includes("mp4")) return `${lower.startsWith("audio/") ? "M4A Audio" : "MP4 Video"}${itag ? ` #${itag}` : ""}`;
  return `${baseType}${itag ? ` #${itag}` : ""}`;
}

function classifyMediaResponse(url, contentType, totalSize) {
  let u;
  try {
    u = new URL(url);
  } catch (_) {
    return null;
  }
  const lowerPath = u.pathname.toLowerCase();
  const lowerUrl = (url || "").split(/[?#]/)[0].toLowerCase();
  const ct = (contentType || "").toLowerCase();

  // 1. YouTube / googlevideo videoplayback detection
  if (u.hostname.endsWith("googlevideo.com") && lowerPath.includes("/videoplayback")) {
    const ump = u.searchParams.get("ump") || "";
    const mime = (u.searchParams.get("mime") || "").toLowerCase();
    const itag = u.searchParams.get("itag") || "";
    const clen = parseInt(u.searchParams.get("clen") || "0", 10) || 0;

    if (ump === "1" || ct.includes("yt-ump")) {
      return {
        key: "yt-sabr-notice",
        url,
        kind: "YouTube SABR Stream",
        label: "YouTube đang phát luồng SABR/MSE (không có link MP4 trực tiếp)",
        isHls: false,
        sabr: true,
        downloadable: false,
        contentType: ct,
        size: clen || totalSize
      };
    }

    if (mime.startsWith("video/") || mime.startsWith("audio/")) {
      const cleanUrl = new URL(u.toString());
      for (const volatileParam of ["range", "rn", "rbuf", "cmo", "cm2rm", "rx"]) {
        cleanUrl.searchParams.delete(volatileParam);
      }
      const key = itag ? `yt:${itag}` : cleanUrl.toString();
      const label = formatReadableYoutubeLabel(mime, itag);
      return {
        key,
        url: cleanUrl.toString(),
        kind: mime.startsWith("audio/") ? "Audio" : "Video",
        label,
        isHls: false,
        sabr: false,
        downloadable: true,
        contentType: mime || ct,
        size: clen || totalSize
      };
    }
    return null;
  }

  // 2. HLS Playlist (.m3u8)
  if (lowerUrl.endsWith(".m3u8") || ct.includes("mpegurl") || ct.includes("x-mpegurl")) {
    return {
      key: `hls:${url}`,
      url,
      kind: "HLS Stream",
      label: "HLS Stream (.m3u8)",
      isHls: true,
      hlsVariantIndex: -1,
      sabr: false,
      downloadable: true,
      contentType: ct,
      size: totalSize
    };
  }

  // 2b. MPEG-DASH Manifest (.mpd)
  if (lowerUrl.endsWith(".mpd") || ct.includes("dash+xml")) {
    return {
      key: `dash:${url}`,
      url,
      kind: "DASH Stream",
      label: "DASH Stream (.mpd)",
      isHls: false,
      isMediaPage: true,
      mediaFormat: "best",
      sabr: false,
      downloadable: true,
      contentType: ct,
      size: totalSize
    };
  }

  // 3. Direct HTML5 Video / Audio streams
  if (ct.startsWith("video/") || /\.(mp4|webm|mkv|mov|flv|m4v)$/.test(lowerUrl)) {
    if (totalSize > 0 && totalSize < 64 * 1024) return null;
    const ext = inferExtensionFromItem(url, ct, false).toUpperCase();
    return {
      key: `vid:${url}`,
      url,
      kind: "Video",
      label: `${ext} Video`,
      isHls: false,
      sabr: false,
      downloadable: true,
      contentType: ct,
      size: totalSize
    };
  }

  if (ct.startsWith("audio/") || /\.(mp3|aac|flac|wav|ogg|m4a)$/.test(lowerUrl)) {
    if (totalSize > 0 && totalSize < 32 * 1024) return null;
    const ext = inferExtensionFromItem(url, ct, false).toUpperCase();
    return {
      key: `aud:${url}`,
      url,
      kind: "Audio",
      label: `${ext} Audio`,
      isHls: false,
      sabr: false,
      downloadable: true,
      contentType: ct,
      size: totalSize
    };
  }

  return null;
}

function parseHlsMasterVariants(text) {
  const lines = String(text || "").split(/\r?\n/);
  const variants = [];
  for (let i = 0; i < lines.length; ++i) {
    const line = lines[i].trim();
    if (!line.startsWith("#EXT-X-STREAM-INF:")) continue;
    const attrs = line.slice("#EXT-X-STREAM-INF:".length);
    const bwMatch = attrs.match(/BANDWIDTH=(\d+)/i);
    const resMatch = attrs.match(/RESOLUTION=(\d+x\d+)/i);
    const bandwidth = bwMatch ? parseInt(bwMatch[1], 10) : 0;
    const resolution = resMatch ? resMatch[1] : "";
    let heightLabel = "";
    if (resolution) {
      const h = parseInt(resolution.split("x")[1] || "0", 10);
      if (h > 0) heightLabel = `${h}p`;
    }
    const mbps = bandwidth > 0 ? ` (${(bandwidth / 1000000).toFixed(1)} Mbps)` : "";
    const label = heightLabel ? `HLS ${heightLabel}${mbps}` : `HLS Variant #${variants.length + 1}${mbps}`;
    variants.push({ index: variants.length, bandwidth, resolution, label });
  }
  return variants;
}

async function probeHlsVariants(tabId, m3u8Url, referer) {
  if (typeof tabId !== "number" || tabId < 0 || !m3u8Url) return;
  const cacheKey = `${tabId}|${m3u8Url}`;
  if (probedHlsUrls.has(cacheKey)) return;
  probedHlsUrls.add(cacheKey);
  if (probedHlsUrls.size > 200) probedHlsUrls.clear();
  try {
    const resp = await fetch(m3u8Url, { credentials: "include" });
    if (!resp.ok) return;
    const text = await resp.text();
    const variants = parseHlsMasterVariants(text);
    if (variants.length <= 1) return;
    for (const v of variants) {
      await recordTabMedia(tabId, {
        key: `hls:${m3u8Url}:var:${v.index}`,
        url: m3u8Url,
        kind: "HLS Stream",
        label: v.label,
        isHls: true,
        hlsVariantIndex: v.index,
        sabr: false,
        downloadable: true,
        contentType: "application/vnd.apple.mpegurl",
        size: 0,
        referer: referer || ""
      });
    }
  } catch (_) {}
}

async function recordTabMedia(tabId, item) {
  if (typeof tabId !== "number" || tabId < 0) return;
  const map = await loadTabMediaMap(tabId);
  const key = item.key || item.url;

  // Replace earlier SABR/MSE notice once a real downloadable stream arrives, or avoid letting SABR notice hide real streams
  if (item.sabr) {
    const hasDownloadable = Array.from(map.values()).some((x) => x.downloadable !== false);
    if (hasDownloadable) return;
  } else {
    map.delete("yt-sabr-notice");
    map.delete("dom-mse-notice");
  }

  if (map.size >= 40 && !map.has(key)) {
    const firstKey = map.keys().next().value;
    map.delete(firstKey);
  }
  map.set(key, { ...item, key, detectedAt: Date.now() });
  await saveTabMediaMap(tabId, map);

  const items = mergeWithVideoPresets(tabUrls.get(tabId) || "", Array.from(map.values()));
  chrome.tabs.sendMessage(tabId, { type: "opendm_media_update", items }).catch(() => {});
}

async function injectContentScriptIntoOpenTabs() {
  if (!chrome.scripting || !chrome.tabs) return;
  try {
    const tabs = await chrome.tabs.query({ url: ["http://*/*", "https://*/*"] });
    for (const tab of tabs) {
      if (typeof tab.id !== "number" || tab.id < 0) continue;
      chrome.scripting.executeScript({
        target: { tabId: tab.id },
        files: ["content.js"]
      }).catch(() => {});
    }
  } catch (_) {}
}

chrome.runtime.onInstalled.addListener(() => {
  chrome.contextMenus.removeAll(() => {
    chrome.contextMenus.create({
      id: "opendm-download-link",
      title: "Download with OpenDM",
      contexts: ["link", "video", "audio", "image"]
    });
    chrome.contextMenus.create({
      id: "opendm-download-page-links",
      title: "Download all links with OpenDM",
      contexts: ["page"]
    });
  });
  injectContentScriptIntoOpenTabs();
});

chrome.runtime.onStartup.addListener(() => {
  injectContentScriptIntoOpenTabs();
});

chrome.contextMenus.onClicked.addListener(async (info, tab) => {
  const pageUrl = (tab && tab.url) ? tab.url : "";
  if (info.menuItemId === "opendm-download-link") {
    const isMediaClick = (info.mediaType === "image" || info.mediaType === "video" || info.mediaType === "audio");
    const targetUrl = isMediaClick ? (info.srcUrl || info.linkUrl) : (info.linkUrl || info.srcUrl);
    if (!targetUrl) return;
    if (targetUrl.startsWith("data:image/")) {
      const m = targetUrl.match(/^data:image\/([a-z0-9+.-]+);/i);
      let ext = m ? m[1].toLowerCase() : "png";
      if (ext === "jpeg") ext = "jpg";
      else if (ext.startsWith("svg")) ext = "svg";
      bypassUntilMs = Date.now() + 3000;
      chrome.downloads.download({
        url: targetUrl,
        filename: `opendm_image.${ext}`,
        saveAs: true
      }).catch(() => {});
      return;
    }
    const cookies = await collectCookiesForUrl(targetUrl);
    await sendNative({
      action: "add_download",
      url: targetUrl,
      referer: pageUrl,
      cookies,
      user_agent: navigator.userAgent,
      auto_start: true,
      prompt_dialog: true
    });
  } else if (info.menuItemId === "opendm-download-page-links" && tab && tab.id >= 0) {
    chrome.tabs.sendMessage(tab.id, { type: "opendm_collect_links" }, async (resp) => {
      if (chrome.runtime.lastError || !resp || !Array.isArray(resp.urls)) return;
      if (resp.urls.length > 0) {
        const cookies = await collectCookiesForUrl(pageUrl);
        await sendNative({
          action: "add_batch",
          urls: resp.urls.slice(0, 500),
          referer: pageUrl,
          cookies
        });
      }
    });
  }
});

chrome.downloads.onDeterminingFilename.addListener((item, suggest) => {
  if (Date.now() < bypassUntilMs) {
    suggest();
    return;
  }
  if (!item || !item.url || (!item.url.startsWith("http://") && !item.url.startsWith("https://"))) {
    suggest();
    return;
  }

  (async () => {
    const prefs = await getPrefs();
    if (!prefs.autoIntercept) {
      suggest();
      return;
    }
    const targetUrl = item.finalUrl || item.url;
    const hostSettings = await getSyncedHostSettings();
    if (isUrlExcluded(targetUrl, hostSettings.excludedSites) || isUrlExcluded(item.referrer || "", hostSettings.excludedSites)) {
      suggest();
      return;
    }

    const activePatterns = hostSettings.interceptPatterns.length > 0
      ? hostSettings.interceptPatterns
      : prefs.interceptExtensions;
    const ext = extFromUrlOrFilename(targetUrl, item.filename);
    const shouldIntercept = extensionMatchesPatterns(ext, activePatterns);
    if (!shouldIntercept) {
      suggest();
      return;
    }

    const cookies = await collectCookiesForUrl(targetUrl);
    const resp = await sendNative({
      action: "add_download",
      url: targetUrl,
      filename: item.filename || "",
      referer: item.referrer || "",
      cookies,
      user_agent: navigator.userAgent,
      auto_start: true,
      prompt_dialog: true
    });

    if (resp && resp.ok) {
      try {
        await chrome.downloads.cancel(item.id);
        await chrome.downloads.erase({ id: item.id });
      } catch (_) {}
      suggest({ cancel: true });
    } else {
      suggest();
    }
  })();

  return true;
});

chrome.webRequest.onHeadersReceived.addListener(
  (details) => {
    if (details.tabId < 0) return;
    if (details.statusCode < 200 || details.statusCode >= 300) return;
    const headers = details.responseHeaders || [];
    let ct = "";
    let contentLen = 0;
    let rangeTotal = 0;
    for (const h of headers) {
      const name = (h.name || "").toLowerCase();
      if (name === "content-type") ct = h.value || "";
      else if (name === "content-length") contentLen = parseInt(h.value || "0", 10) || 0;
      else if (name === "content-range") rangeTotal = parseContentRangeTotal(h.value);
    }
    const totalSize = rangeTotal > 0 ? rangeTotal : contentLen;
    const item = classifyMediaResponse(details.url, ct, totalSize);
    if (!item) return;

    const ref = details.initiator || details.documentUrl || "";
    recordTabMedia(details.tabId, {
      ...item,
      referer: ref
    });
    if (item.isHls && (typeof item.hlsVariantIndex !== "number" || item.hlsVariantIndex < 0)) {
      probeHlsVariants(details.tabId, details.url, ref);
    }
  },
  { urls: ["http://*/*", "https://*/*"] },
  ["responseHeaders"]
);

chrome.tabs.onRemoved.addListener((tabId) => {
  tabUrls.delete(tabId);
  clearTabMedia(tabId);
});

chrome.tabs.onUpdated.addListener((tabId, changeInfo) => {
  if (changeInfo.url) {
    const prev = tabUrls.get(tabId);
    if (prev !== changeInfo.url) {
      tabUrls.set(tabId, changeInfo.url);
      clearTabMedia(tabId);
    }
  }
});

chrome.runtime.onMessage.addListener((msg, sender, sendResponse) => {
  if (!msg) return;

  if (msg.type === "opendm_alt_bypass") {
    bypassUntilMs = Date.now() + 3000;
    return;
  }

  if (msg.type === "opendm_get_tab_media") {
    (async () => {
      let tabUrl = msg.tabUrl || tabUrls.get(msg.tabId) || "";
      if (!tabUrl && chrome.tabs && chrome.tabs.get && typeof msg.tabId === "number") {
        try {
          const t = await chrome.tabs.get(msg.tabId);
          if (t && t.url) {
            tabUrl = t.url;
            tabUrls.set(msg.tabId, tabUrl);
          }
        } catch (_) {}
      }
      const map = await loadTabMediaMap(msg.tabId);
      sendResponse({ items: mergeWithVideoPresets(tabUrl, Array.from(map.values())) });
    })();
    return true;
  }

  if (msg.type === "opendm_get_active_media") {
    const tabId = sender.tab ? sender.tab.id : -1;
    const tabUrl = (sender.tab && sender.tab.url) || tabUrls.get(tabId) || "";
    if (tabId >= 0 && tabUrl) tabUrls.set(tabId, tabUrl);
    loadTabMediaMap(tabId).then((map) => {
      sendResponse({ items: mergeWithVideoPresets(tabUrl, Array.from(map.values())) });
    });
    return true;
  }

  if (msg.type === "opendm_report_dom_media") {
    const tabId = sender.tab ? sender.tab.id : -1;
    if (tabId < 0) return;
    (async () => {
      const urls = Array.isArray(msg.urls) ? msg.urls : [];
      for (const u of urls) {
        if (typeof u === "string" && (u.startsWith("http://") || u.startsWith("https://"))) {
          const item = classifyMediaResponse(u, "", 0) || {
            key: `dom:${u}`,
            url: u,
            kind: "Video",
            label: "HTML5 Video",
            isHls: u.toLowerCase().includes(".m3u8"),
            sabr: false,
            downloadable: true,
            contentType: "",
            size: 0
          };
          await recordTabMedia(tabId, { ...item, referer: msg.pageUrl || "" });
        }
      }
      if (msg.hasActiveBlobVideo) {
        const map = await loadTabMediaMap(tabId);
        if (map.size === 0) {
          const host = (() => {
            try { return new URL(msg.pageUrl || "").hostname.toLowerCase(); } catch (_) { return ""; }
          })();
          const isYt = host.endsWith("youtube.com") || host.endsWith("youtu.be");
          await recordTabMedia(tabId, {
            key: "dom-mse-notice",
            url: msg.pageUrl || "",
            kind: isYt ? "YouTube SABR/MSE Stream" : "Protected MSE Stream",
            label: isYt
              ? "YouTube đang phát luồng MSE/SABR (không có file MP4 trực tiếp)"
              : "Video dùng luồng MediaSource (MSE) phân mảnh",
            isHls: false,
            sabr: true,
            downloadable: false,
            contentType: "",
            size: 0,
            referer: msg.pageUrl || ""
          });
        }
      }
      const pageUrl = msg.pageUrl || (sender.tab && sender.tab.url) || "";
      if (pageUrl) tabUrls.set(tabId, pageUrl);
      const latest = await loadTabMediaMap(tabId);
      sendResponse({ items: mergeWithVideoPresets(pageUrl, Array.from(latest.values())) });
    })();
    return true;
  }

  if (msg.type === "opendm_send_download") {
    const tabTitle = msg.title || (sender.tab && sender.tab.title) || "";
    const fname = buildDownloadFilename(msg.filename || "", tabTitle, msg);
    const refUrl = msg.referer || (sender.tab && sender.tab.url) || "";
    (async () => {
      const cookies = await collectCookiesForUrl(msg.url) || await collectCookiesForUrl(refUrl);
      const resp = await sendNative({
        action: "add_download",
        url: msg.url,
        filename: fname,
        referer: refUrl,
        cookies,
        user_agent: navigator.userAgent,
        is_hls: Boolean(msg.isHls),
        hls_variant_index: typeof msg.hlsVariantIndex === "number" ? msg.hlsVariantIndex : -1,
        is_media_page: Boolean(msg.isMediaPage),
        media_format: msg.mediaFormat || "",
        auto_start: true,
        prompt_dialog: true
      });
      sendResponse(resp);
    })();
    return true;
  }

  if (msg.type === "opendm_ping") {
    sendNative({ action: "ping" }).then(sendResponse);
    return true;
  }
});
