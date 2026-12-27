"use strict";

const repository = "MuggyWinner8149/MuggyRino";
const github = "https://github.com/" + repository;
const api = "https://api.github.com/repos/" + repository + "/releases/latest";
const macAssets = [
  ["MuggyRino-macos-universal.dmg", "Universal DMG"],
  ["MuggyRino-macos-universal-preview.dmg", "Universal DMG preview"],
];
const builds = {
  mac: macAssets,
  windows: [
    ["MuggyRino-windows-x64-setup.exe", "x64 Setup"],
    ["MuggyRino-windows-x64-portable.zip", "x64 Portable ZIP"],
    ["MuggyRino-windows-arm64-setup.exe", "Arm64 Setup"],
    ["MuggyRino-windows-arm64-portable.zip", "Arm64 Portable ZIP"],
  ],
  linux: [
    ["MuggyRino-linux-x86_64.AppImage", "x86-64 AppImage"],
    ["MuggyRino-linux-aarch64.AppImage", "Arm64 AppImage"],
  ],
};

function validatedRelease(data) {
  const tag = data?.tag_name;
  if (typeof tag !== "string" || !/^v[0-9]{1,6}\.[0-9]{1,6}\.[0-9]{1,6}$/.test(tag) ||
      data.draft || data.prerelease || !Array.isArray(data.assets)) {
    return null;
  }
  const assets = new Map();
  for (const build of Object.values(builds).flat()) {
    const [name] = build;
    const asset = data.assets.find(item => item?.name === name && item.state === "uploaded" &&
      Number.isSafeInteger(item.size) && item.size > 0);
    if (asset) {
      assets.set(name, {
        url: github + "/releases/download/" + encodeURIComponent(tag) + "/" + name,
        size: asset.size,
      });
    }
  }
  return assets.size > 0 ? {tag, assets} : null;
}

function currentPlatform() {
  const platform = navigator.userAgentData?.platform || navigator.platform || "";
  if (/iPad|iPhone|Android/i.test(navigator.userAgent) ||
      (/Mac/i.test(platform) && navigator.maxTouchPoints > 1)) {
    return "";
  }
  if (/Mac/i.test(platform)) return "mac";
  if (/Win/i.test(platform)) return "windows";
  if (/Linux/i.test(platform)) return "linux";
  return "";
}

function render(release) {
  const version = document.getElementById("version");
  version.textContent = "Latest public release · " + release.tag;
  for (const [platform, definitions] of Object.entries(builds)) {
    const list = document.querySelector('[data-builds="' + platform + '"]');
    const links = definitions.flatMap(([name, label]) => {
      const asset = release.assets.get(name);
      if (!asset) return [];
      const anchor = document.createElement("a");
      const size = document.createElement("small");
      anchor.href = asset.url;
      anchor.append(label);
      size.textContent = new Intl.NumberFormat(undefined, {maximumFractionDigits: 1})
        .format(asset.size / (1024 * 1024)) + " MiB";
      anchor.append(size);
      return [anchor];
    });
    if (links.length === 0) {
      const unavailable = document.createElement("p");
      unavailable.textContent = "No build is listed for this release.";
      list.replaceChildren(unavailable);
    } else {
      list.replaceChildren(...links);
    }
  }

  document.getElementById("mac-preview").hidden = !release.assets.has(macAssets[1][0]);
  const recommended = document.getElementById("recommended");
  const platform = currentPlatform();
  if (platform === "mac") {
    const mac = macAssets.find(([name]) => release.assets.has(name));
    recommended.href = mac ? release.assets.get(mac[0]).url : "#mac";
    recommended.textContent = mac ? "Download for Mac" : "Choose Mac build";
  } else {
    recommended.href = platform ? "#" + platform : "#builds";
    recommended.textContent = platform === "windows" ? "Choose Windows build" :
      platform === "linux" ? "Choose Linux build" : "Find your download";
  }
}

async function readRelease(url, options) {
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), 4000);
  try {
    const result = await fetch(url, {...options, signal: controller.signal});
    if (!result.ok) return null;
    return validatedRelease(await result.json());
  } finally {
    clearTimeout(timer);
  }
}

async function loadDownloads() {
  try {
    const cached = await readRelease("release.json");
    if (cached) render(cached);
  } catch {
    // The static release links stay usable if the bundled metadata is missing.
  }

  try {
    const current = await readRelease(api, {
      credentials: "omit",
      referrerPolicy: "no-referrer",
      headers: {"Accept": "application/vnd.github+json"},
    });
    if (current) render(current);
  } catch {
    // GitHub can rate-limit a shared network. Keep the last published listing.
  }
}

void loadDownloads();
