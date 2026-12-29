const SYSTEMS = {
  rendering: {
    label: "rendering / 1920x1080",
    src: "assets/sys-rendering.webp",
    alt: "Multi-Backend PBR & Sky showcase",
    specs: [
      "Backends: DX12, DX11, Vulkan 1.4, OpenGL 4.6, Metal",
      "Shadows: 2048x2048 3x3 PCF",
      "Sky: Rayleigh/Mie + FBM Clouds",
      "Post: Bloom, ACES Filmic, MSAA 16x"
    ]
  },
  physics: {
    label: "physics / 1920x1080",
    src: "assets/sys-physics.webp",
    alt: "NVIDIA PhysX 5 simulation showcase",
    specs: [
      "Solver: NVIDIA PhysX 5.13.0",
      "Rigid Bodies & Raycast/Overlap Queries",
      "Wheeled Vehicle & Suspension Rig",
      "Character Controller, Cloth & Ragdoll"
    ]
  },
  scripting: {
    label: "scripting / 1920x1080",
    src: "assets/sys-scripting.webp",
    alt: "Blueprint, Lua, and Muss scripting showcase",
    specs: [
      "Visual Blueprints (.piblueprint)",
      "Lua 5.4.7 Runtime VM",
      "Muss 0.5.0 via Rust FFI",
      "Project-root relative script resolution"
    ]
  },
  export: {
    label: "export / 1920x1080",
    src: "assets/sys-export.webp",
    alt: "Windows and Android APK export showcase",
    specs: [
      "Windows: PiRuntime.exe + AES-256-GCM .pak",
      "Android: Gradle APK (arm64-v8a / armv7 / x86_64)",
      "Mobile: 3-pass GLES 3.0 PBR parity",
      "Assets: .pimesh + .pitex mipmapped"
    ]
  }
};

let allModules = [];
let activeCat = "All";

function esc(s) {
  return String(s ?? "")
    .replaceAll("&", "&amp;")
    .replaceAll("<", "&lt;")
    .replaceAll(">", "&gt;")
    .replaceAll('"', "&quot;");
}

function wireFrameFallbacks() {
  document.querySelectorAll(".frame img").forEach((img) => {
    const frame = img.closest(".frame");
    const check = () => {
      if (!img.complete || img.naturalWidth === 0) {
        frame.classList.add("is-missing");
      } else {
        frame.classList.remove("is-missing");
      }
    };
    img.addEventListener("load", () => frame.classList.remove("is-missing"));
    img.addEventListener("error", () => frame.classList.add("is-missing"));
    if (img.complete) check();
  });
}

function selectSystem(key) {
  const data = SYSTEMS[key];
  if (!data) return;

  document.querySelectorAll(".sys-item").forEach((b) => {
    const active = b.dataset.sys === key;
    b.classList.toggle("active", active);
    b.setAttribute("aria-selected", active ? "true" : "false");
  });

  const frame = document.getElementById("sys-frame");
  const img = document.getElementById("sys-img");
  document.getElementById("sys-fallback-label").textContent = data.label;
  document.getElementById("sys-fallback-path").textContent = data.src;
  frame.dataset.slot = data.src;
  frame.classList.remove("is-missing");
  img.alt = data.alt;
  img.src = data.src;

  document.getElementById("sys-spec-bar").innerHTML = data.specs
    .map((s) => `<span>${esc(s)}</span>`)
    .join("");
}

function renderModules() {
  const tbody = document.getElementById("mod-tbody");
  const rows = activeCat === "All"
    ? allModules
    : allModules.filter((m) => m.category === activeCat);

  if (!rows.length) {
    tbody.innerHTML = `<tr><td colspan="4" class="muted mono">No modules in this category.</td></tr>`;
    return;
  }

  tbody.innerHTML = rows.map((m) => `
    <tr>
      <td>
        <div class="mod-name">${esc(m.name)}</div>
        <div class="mod-desc">${esc(m.description)}</div>
      </td>
      <td class="muted">${esc(m.category)}</td>
      <td class="mono muted">${esc(m.version)}</td>
      <td class="mono muted">${esc(m.size || "—")}</td>
    </tr>
  `).join("");
}

async function loadModules() {
  try {
    const res = await fetch("modules.json");
    if (!res.ok) throw new Error();
    const data = await res.json();
    allModules = data.modules || [];
    renderModules();
  } catch {
    document.getElementById("mod-tbody").innerHTML =
      `<tr><td colspan="4" class="muted mono">Failed to load modules.json.</td></tr>`;
  }
}

function fmtMB(bytes) {
  return `${(bytes / 1048576).toFixed(2)} MB`;
}

async function loadReleases() {
  const root = document.getElementById("release-list");
  try {
    const res = await fetch("https://api.github.com/repos/omrcooking/PiEngine/releases");
    if (!res.ok) throw new Error();
    const list = await res.json();
    if (!Array.isArray(list) || !list.length) {
      root.innerHTML = `<div class="release-row muted mono">No releases published yet.</div>`;
      return;
    }

    const latest = list[0];
    const assets = latest.assets || [];
    const launcherSetup = assets.find((a) => a.name.toLowerCase().includes("launcher") && a.name.toLowerCase().endsWith("-setup.exe"));
    const launcherZip = assets.find((a) => a.name.toLowerCase().includes("launcher") && a.name.endsWith(".zip"));
    const launcher = launcherSetup || launcherZip;
    const engine = assets.find((a) => a.name.toLowerCase().includes("win64") && !a.name.toLowerCase().includes("launcher") && a.name.endsWith(".zip"));

    document.getElementById("hero-version").textContent = latest.tag_name;
    document.getElementById("hero-date").textContent = `Windows x64 · ${(latest.published_at || "").slice(0, 10)}`;

    if (launcher) {
      document.getElementById("hero-launcher-btn").href = launcher.browser_download_url;
      document.getElementById("hero-launcher-btn").textContent = launcherSetup
        ? `Download Installer (${fmtMB(launcher.size)})`
        : `Download Launcher (${fmtMB(launcher.size)})`;
      document.getElementById("nav-dl-btn").href = launcher.browser_download_url;
      document.getElementById("nav-dl-btn").textContent = launcherSetup ? "Download Installer" : "Download Launcher";
    }
    if (engine) {
      document.getElementById("hero-engine-btn").href = engine.browser_download_url;
      document.getElementById("hero-engine-btn").textContent = `Engine ZIP (${fmtMB(engine.size)})`;
    }

    root.innerHTML = list.map((rel) => {
      const rAssets = (rel.assets || []).map((a) => {
        const isL = a.name.toLowerCase().includes("launcher");
        const cls = isL ? "btn btn-primary btn-sm" : "btn btn-secondary btn-sm";
        return `<a class="${cls}" href="${esc(a.browser_download_url)}">${esc(a.name)} (${fmtMB(a.size)})</a>`;
      }).join("");

      const digests = (rel.assets || [])
        .filter((a) => a.digest && a.digest.startsWith("sha256:"))
        .map((a) => {
          const hash = a.digest.slice(7);
          return `
            <div class="sha-row mono">
              <span>${esc(a.name)}:</span>
              <span class="sha-val">${esc(hash)}</span>
              <button class="copy-btn" data-copy="${esc(hash)}">Copy SHA256</button>
            </div>`;
        }).join("");

      return `
        <div class="release-row">
          <div class="rel-top">
            <div class="rel-title">
              <strong>${esc(rel.name || rel.tag_name)}</strong>
              <span class="mono muted">${esc((rel.published_at || "").slice(0, 10))}</span>
            </div>
            <div class="rel-assets">${rAssets}</div>
          </div>
          ${digests}
        </div>`;
    }).join("");

    root.querySelectorAll(".copy-btn").forEach((btn) => {
      btn.addEventListener("click", async () => {
        try {
          await navigator.clipboard.writeText(btn.dataset.copy);
          const orig = btn.textContent;
          btn.textContent = "Copied";
          setTimeout(() => { btn.textContent = orig; }, 1400);
        } catch {}
      });
    });
  } catch {
    root.innerHTML = `<div class="release-row muted mono">Could not load releases from GitHub API.</div>`;
  }
}

document.querySelectorAll(".sys-item").forEach((btn) => {
  btn.addEventListener("click", () => selectSystem(btn.dataset.sys));
});

document.querySelectorAll("#mod-filters .filter-btn").forEach((btn) => {
  btn.addEventListener("click", () => {
    document.querySelectorAll("#mod-filters .filter-btn").forEach((b) => b.classList.remove("active"));
    btn.classList.add("active");
    activeCat = btn.dataset.cat;
    renderModules();
  });
});

wireFrameFallbacks();
selectSystem("rendering");
loadModules();
loadReleases();
