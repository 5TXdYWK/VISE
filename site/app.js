/* VISE Developer Portal & GTA VI 1.0.2.1 Native Database Browser
 * Zero-dependency vanilla ES6+.
 */

(function () {
  "use strict";

  const PAGE_SIZE = 60;
  const FLAG_OFFICIAL_NAMED = 1 << 0;
  const FLAG_UNNAMED_HEX = 1 << 1;
  const FLAG_ABI_PATCH = 1 << 2;
  const FLAG_NOOP_STUB = 1 << 3;
  const FLAG_CRASH_HAZARD = 1 << 4;
  const FLAG_IMPL_ALIAS = 1 << 5;
  const FLAG_BASELINE_CONF = 1 << 6;

  const SEVERITY_META = {
    critical_crash_hazard: { label: "CRASH HAZARD", chipClass: "chip-hazard", rank: 0 },
    high_abi_mismatch: { label: "HIGH ABI DIFF", chipClass: "chip-high", rank: 1 },
    medium_behavior_stub: { label: "BEHAVIOR / STUB", chipClass: "chip-medium", rank: 2 },
    info_any_upgrade: { label: "TYPE UPGRADE", chipClass: "chip-info", rank: 3 },
  };

  const state = {
    data: null,
    natives: [],
    byHash: new Map(),
    byFullName: new Map(),
    namespaces: [],
    severities: [],
    categories: [],
    imageBase: 0x140000000n,

    selectedNs: "ALL",
    nsQuery: "",
    query: "",
    filter: "all",
    sort: "relevance",
    page: 1,
    expandedHash: null,
    filtered: [],
  };

  const els = {
    themeToggle: document.getElementById("theme-toggle"),
    themeLabel: document.getElementById("theme-label"),
    statTotal: document.getElementById("stat-total"),
    statNamespaces: document.getElementById("stat-namespaces"),
    statPatches: document.getElementById("stat-patches"),
    statHazards: document.getElementById("stat-hazards"),
    statNoops: document.getElementById("stat-noops"),

    nsSidebar: document.getElementById("ns-sidebar"),
    toggleNsDrawer: document.getElementById("toggle-ns-drawer"),
    mobileNsActive: document.getElementById("mobile-ns-active"),
    nsSearch: document.getElementById("ns-search"),
    nsList: document.getElementById("ns-list"),

    nativeSearch: document.getElementById("native-search"),
    clearSearch: document.getElementById("clear-search"),
    filterPills: document.getElementById("filter-pills"),
    sortSelect: document.getElementById("sort-select"),
    resetFilters: document.getElementById("reset-filters"),
    copyFilterLink: document.getElementById("copy-filter-link"),
    resultsSummary: document.getElementById("results-summary"),
    nativeList: document.getElementById("native-list"),
    paginationInfo: document.getElementById("pagination-info"),
    paginationControls: document.getElementById("pagination-controls"),

    lightbox: document.getElementById("lightbox"),
    lightboxImg: document.getElementById("lightbox-img"),
    lightboxCaption: document.getElementById("lightbox-caption"),
    lightboxClose: document.getElementById("lightbox-close"),
    toast: document.getElementById("toast"),
  };

  let toastTimer = null;

  function showToast(message) {
    if (!els.toast) return;
    els.toast.textContent = message;
    els.toast.classList.add("show");
    clearTimeout(toastTimer);
    toastTimer = setTimeout(function () {
      els.toast.classList.remove("show");
    }, 2000);
  }

  function escapeHtml(str) {
    return String(str)
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;")
      .replace(/'/g, "&#39;");
  }

  function formatNumber(n) {
    return Number(n).toLocaleString("en-US");
  }

  async function copyText(text, label) {
    try {
      if (navigator.clipboard && navigator.clipboard.writeText) {
        await navigator.clipboard.writeText(text);
      } else {
        const ta = document.createElement("textarea");
        ta.value = text;
        ta.style.position = "fixed";
        ta.style.opacity = "0";
        document.body.appendChild(ta);
        ta.select();
        document.execCommand("copy");
        document.body.removeChild(ta);
      }
      showToast(label ? "Copied " + label : "Copied to clipboard");
    } catch (_err) {
      showToast("Clipboard copy failed");
    }
  }

  /* ---------- Theme Toggle ---------- */

  function initTheme() {
    let saved = "vice-dusk";
    try {
      const stored = localStorage.getItem("vise-portal-theme");
      if (stored === "midnight" || stored === "vice-dusk") saved = stored;
    } catch (_e) {
      // Ignore storage access errors
    }
    applyTheme(saved);

    if (els.themeToggle) {
      els.themeToggle.addEventListener("click", function () {
        const current = document.documentElement.getAttribute("data-theme");
        const next = current === "midnight" ? "vice-dusk" : "midnight";
        applyTheme(next);
        try {
          localStorage.setItem("vise-portal-theme", next);
        } catch (_e) {
          // Ignore storage access errors
        }
      });
    }
  }

  function applyTheme(theme) {
    document.documentElement.setAttribute("data-theme", theme);
    if (els.themeLabel) {
      els.themeLabel.textContent = theme === "midnight" ? "Midnight" : "Vice Dusk";
    }
  }

  /* ---------- Quick Start Tabs & Code Copy ---------- */

  function initTabs() {
    const tabBtns = document.querySelectorAll(".tab-btn[data-tab]");
    const tabPanels = document.querySelectorAll(".tab-panel");

    tabBtns.forEach(function (btn) {
      btn.addEventListener("click", function () {
        const target = btn.getAttribute("data-tab");
        tabBtns.forEach(function (b) {
          const active = b === btn;
          b.classList.toggle("active", active);
          b.setAttribute("aria-selected", active ? "true" : "false");
        });
        tabPanels.forEach(function (panel) {
          panel.classList.toggle("active", panel.id === "panel-" + target);
        });
      });
    });

    document.querySelectorAll(".copy-code-btn[data-copy-target]").forEach(function (btn) {
      btn.addEventListener("click", function () {
        const targetId = btn.getAttribute("data-copy-target");
        const codeEl = document.getElementById(targetId);
        if (codeEl) {
          copyText(codeEl.textContent || "", "snippet");
        }
      });
    });
  }

  /* ---------- Lightbox ---------- */

  function initLightbox() {
    document.querySelectorAll("[data-lightbox]").forEach(function (el) {
      el.addEventListener("click", function () {
        const src = el.getAttribute("data-lightbox");
        const caption = el.getAttribute("data-caption") || "";
        if (!src || !els.lightbox) return;
        els.lightboxImg.src = src;
        els.lightboxImg.alt = caption;
        els.lightboxCaption.textContent = caption;
        els.lightbox.classList.remove("hidden");
      });
    });

    function closeLightbox() {
      if (!els.lightbox) return;
      els.lightbox.classList.add("hidden");
      els.lightboxImg.src = "";
    }

    if (els.lightboxClose) {
      els.lightboxClose.addEventListener("click", closeLightbox);
    }
    if (els.lightbox) {
      els.lightbox.addEventListener("click", function (ev) {
        if (ev.target === els.lightbox) closeLightbox();
      });
    }

    document.addEventListener("keydown", function (ev) {
      if (ev.key === "Escape" && els.lightbox && !els.lightbox.classList.contains("hidden")) {
        closeLightbox();
      }
    });
  }

  /* ---------- Fuzzy Scoring & Highlighting ---------- */

  function fuzzySubsequenceScore(needle, haystack) {
    let ni = 0;
    let score = 0;
    let consecutive = 0;
    const nLen = needle.length;
    const hLen = haystack.length;
    if (nLen === 0 || nLen > hLen) return -1;

    for (let hi = 0; hi < hLen && ni < nLen; hi++) {
      if (haystack.charCodeAt(hi) === needle.charCodeAt(ni)) {
        consecutive++;
        const atBoundary = hi === 0 || haystack[hi - 1] === "_" || haystack[hi - 1] === ":";
        score += 10 + consecutive * 6 + (atBoundary ? 14 : 0);
        ni++;
      } else {
        consecutive = 0;
      }
    }
    if (ni !== nLen) return -1;
    // Prefer shorter symbols for equally matching subsequences
    return score - Math.min(30, hLen - nLen);
  }

  function scoreNative(item, qLower, qCompactHex) {
    if (!qLower) return 1;

    // 1. Exact hash / RVA match
    if (qCompactHex) {
      if (item.hashLower === qLower || item.hashBare === qCompactHex) return 10000;
      if (item.rvaLower === qLower || item.rvaBare === qCompactHex) return 9500;
      if (item.hashBare.includes(qCompactHex)) return 7500;
      if (item.rvaBare.includes(qCompactHex)) return 7000;
    }

    // 2. Exact symbol or full name match
    if (item.symLower === qLower || item.fullLower === qLower) return 9000;

    // 3. Prefix matches
    if (item.symLower.startsWith(qLower)) return 6500 - item.symLower.length;
    if (item.fullLower.startsWith(qLower)) return 6000 - item.fullLower.length;

    // 4. Multi-token AND match (space-separated keywords)
    if (qLower.includes(" ")) {
      const tokens = qLower.split(/\s+/).filter(Boolean);
      let total = 0;
      for (let i = 0; i < tokens.length; i++) {
        const tok = tokens[i];
        if (item.searchBlob.includes(tok)) {
          total += item.fullLower.includes(tok) ? 1200 : 400;
        } else {
          return -1;
        }
      }
      return 3000 + total;
    }

    // 5. Substring matches
    const symIdx = item.symLower.indexOf(qLower);
    if (symIdx !== -1) return 5200 - symIdx * 8 - item.symLower.length;

    const fullIdx = item.fullLower.indexOf(qLower);
    if (fullIdx !== -1) return 4500 - fullIdx * 6;

    // 6. ABI note / signature substring match
    if (item.patchBlob && item.patchBlob.includes(qLower)) return 2600;

    // 7. Fuzzy subsequence on symbol name (for queries >= 3 chars)
    if (qLower.length >= 3) {
      const fz = fuzzySubsequenceScore(qLower, item.symLower);
      if (fz > 0) return 1000 + fz;
      const fzFull = fuzzySubsequenceScore(qLower, item.fullLower);
      if (fzFull > 0) return 600 + fzFull;
    }

    return -1;
  }

  function highlightMatch(text, rawQuery) {
    const safe = escapeHtml(text);
    const q = rawQuery.trim();
    if (!q || q.includes(" ") || q.length < 2) return safe;

    const lower = text.toLowerCase();
    const qLower = q.toLowerCase();
    const idx = lower.indexOf(qLower);
    if (idx !== -1) {
      return (
        escapeHtml(text.slice(0, idx)) +
        '<mark class="hl">' +
        escapeHtml(text.slice(idx, idx + q.length)) +
        "</mark>" +
        escapeHtml(text.slice(idx + q.length))
      );
    }
    return safe;
  }

  /* ---------- C++20 & Luau Snippet Generators ---------- */

  function parseVerifiedSig(sig) {
    if (!sig || !sig.includes("->")) return null;
    const parts = sig.split("->");
    const rawArgs = parts[0].trim();
    const rawRet = (parts[1] || "").trim();
    const args = rawArgs ? rawArgs.split(",").map(function (s) { return s.trim(); }).filter(Boolean) : [];
    return { args: args, ret: rawRet };
  }

  function buildCppSnippet(item) {
    const constExpr = "vise::natives::" + item.ns + "::" + item.sym;
    const parsed = item.p && item.p.xs ? parseVerifiedSig(item.p.xs) : null;

    const lines = [
      "// " + item.fullName + " (" + item.h + " @ RVA " + item.r + ")",
      "vise::NativeCall call{};",
    ];

    if (item.f & FLAG_NOOP_STUB) {
      lines.push("// Note: 1.0.2.1 handler is a NOOP / constant stub.");
    }
    if (item.f & FLAG_CRASH_HAZARD) {
      lines.push("// WARNING: Binary-audited crash/overflow hazard — check ABI notes!");
    }

    if (parsed) {
      parsed.args.forEach(function (tok, idx) {
        const lower = tok.toLowerCase();
        const pName = "p" + idx;
        if (lower === "h" || lower === "handle") {
          lines.push("call.push_handle(" + pName + "); // 16-byte entity handle");
        } else if (lower === "v3" || lower === "vec3") {
          lines.push("call.push_vec3(vise::Vec3{0.0f, 0.0f, 0.0f}); // 16-byte Vec3");
        } else if (lower === "b" || lower === "bool") {
          lines.push("call.push_bool(false); // " + pName);
        } else if (lower === "f32" || lower === "float") {
          lines.push("call.push_f32(0.0f); // " + pName);
        } else if (lower === "i32" || lower === "int") {
          lines.push("call.push_i32(0); // " + pName);
        } else if (lower === "u32") {
          lines.push("call.push_u32(0u); // " + pName);
        } else if (lower === "u64" || lower === "i64" || lower.includes("ptr") || lower.includes("*")) {
          lines.push("call.push_u64(0ULL); // " + pName + " (" + tok + ")");
        } else {
          lines.push("// " + pName + ": raw ABI token '" + tok + "' — push matching slots");
          lines.push("call.push_u64(0ULL);");
        }
      });

      lines.push("if (g_host.invoke_native(" + constExpr + ", call) == VISE_OK) {");
      const ret = parsed.ret.toLowerCase();
      if (!ret || ret === "void") {
        lines.push("    // void return");
      } else if (ret === "h" || ret === "handle") {
        lines.push("    const vise::NativeHandle res = call.return_handle();");
      } else if (ret === "v3" || ret === "vec3") {
        lines.push("    const vise::Vec3 res = call.return_vec3();");
      } else if (ret === "b" || ret === "bool") {
        lines.push("    const bool res = call.return_bool();");
      } else if (ret === "f32" || ret === "float") {
        lines.push("    const float res = call.return_f32();");
      } else if (ret === "i32") {
        lines.push("    const std::int32_t res = call.return_i32();");
      } else if (ret === "u32") {
        lines.push("    const std::uint32_t res = call.return_u32();");
      } else if (ret === "u64" || ret === "i64") {
        lines.push("    const std::uint64_t res = call.return_u64();");
      } else {
        lines.push("    // Return layout: " + parsed.ret + " (128B AVX2 return buffer)");
        lines.push("    const std::uint64_t raw0 = call.return_u64(0u);");
      }
      lines.push("}");
    } else {
      lines.push("// Push arguments via call.push_i32 / push_f32 / push_bool / push_handle / push_vec3");
      lines.push("if (g_host.invoke_native(" + constExpr + ", call) == VISE_OK) {");
      lines.push("    // Read return value via call.return_i32() / return_handle() / return_vec3()");
      lines.push("}");
    }

    return lines.join("\n");
  }

  function mapToLuauToken(tok) {
    const lower = tok.toLowerCase();
    if (lower === "i32" || lower === "u32" || lower === "f32" || lower === "i64" || lower === "u64") {
      return lower;
    }
    if (lower === "b" || lower === "bool") return "b";
    if (lower === "h" || lower === "handle") return "h";
    if (lower === "v3" || lower === "vec3") return "v3";
    return null;
  }

  function sampleLuauArg(tok) {
    if (tok === "b") return "false";
    if (tok === "f32") return "0.0";
    if (tok === "h") return "ped";
    if (tok === "v3") return "0.0, 0.0, 0.0";
    return "0";
  }

  function buildLuauSnippet(item) {
    const parsed = item.p && item.p.xs ? parseVerifiedSig(item.p.xs) : null;
    const lines = [
      "-- " + item.fullName + " (" + item.h + " @ RVA " + item.r + ")",
    ];

    if (item.f & FLAG_NOOP_STUB) {
      lines.push("-- Note: 1.0.2.1 handler is a NOOP / constant stub.");
    }
    if (item.f & FLAG_CRASH_HAZARD) {
      lines.push("-- WARNING: Binary-audited crash/overflow hazard — check ABI notes!");
    }

    if (parsed) {
      const luauArgs = [];
      let unsupported = false;
      for (let i = 0; i < parsed.args.length; i++) {
        const mapped = mapToLuauToken(parsed.args[i]);
        if (!mapped) {
          unsupported = true;
          break;
        }
        luauArgs.push(mapped);
      }

      const retMapped = parsed.ret && parsed.ret.toLowerCase() !== "void"
        ? mapToLuauToken(parsed.ret)
        : "";
      if (parsed.ret && parsed.ret.toLowerCase() !== "void" && !retMapped) {
        unsupported = true;
      }

      if (!unsupported) {
        const sigStr = luauArgs.join(",") + "->" + (retMapped || "");
        const argValues = luauArgs.map(sampleLuauArg);
        const callArgs = argValues.length ? ", " + argValues.join(", ") : "";
        const lhs = retMapped === "v3"
          ? "local ok, x, y, z"
          : (retMapped ? "local ok, res" : "local ok");
        lines.push(lhs + ' = pcall(vise.native.call, "' + item.fullName + '", "' + sigStr + '"' + callArgs + ")");
        return lines.join("\n");
      }

      lines.push("-- Complex native ABI (" + item.p.xs + "): prefer C++20 plugin for raw pointers / AVX2 structs.");
    }

    lines.push('-- Replace "<args>-><ret>" with slot tokens: i32, u32, b, f32, i64, u64, h, v3');
    lines.push('local ok, res = pcall(vise.native.call, "' + item.fullName + '", "->")');
    return lines.join("\n");
  }

  /* ---------- Filtering, Sorting & Rendering ---------- */

  function matchesFilter(item, filter) {
    switch (filter) {
      case "named":
        return (item.f & FLAG_OFFICIAL_NAMED) !== 0;
      case "community":
        return (item.f & FLAG_OFFICIAL_NAMED) === 0 && (item.f & FLAG_UNNAMED_HEX) === 0;
      case "unnamed":
        return (item.f & FLAG_UNNAMED_HEX) !== 0;
      case "abi":
        return (item.f & FLAG_ABI_PATCH) !== 0;
      case "noop":
        return (item.f & FLAG_NOOP_STUB) !== 0;
      case "hazard":
        return (item.f & FLAG_CRASH_HAZARD) !== 0;
      case "alias":
        return (item.f & FLAG_IMPL_ALIAS) !== 0;
      default:
        return true;
    }
  }

  function updatePillCounts() {
    const counts = {
      all: 0,
      named: 0,
      community: 0,
      unnamed: 0,
      abi: 0,
      noop: 0,
      hazard: 0,
      alias: 0,
    };

    const nsFilter = state.selectedNs;
    for (let i = 0; i < state.natives.length; i++) {
      const it = state.natives[i];
      if (nsFilter !== "ALL" && it.ns !== nsFilter) continue;
      counts.all++;
      const f = it.f;
      if (f & FLAG_OFFICIAL_NAMED) counts.named++;
      else if (f & FLAG_UNNAMED_HEX) counts.unnamed++;
      else counts.community++;

      if (f & FLAG_ABI_PATCH) counts.abi++;
      if (f & FLAG_NOOP_STUB) counts.noop++;
      if (f & FLAG_CRASH_HAZARD) counts.hazard++;
      if (f & FLAG_IMPL_ALIAS) counts.alias++;
    }

    document.querySelectorAll(".pill-count[data-count]").forEach(function (el) {
      const key = el.getAttribute("data-count");
      if (key in counts) {
        el.textContent = formatNumber(counts[key]);
      }
    });
  }

  function applyFiltersAndRender(resetPage) {
    if (resetPage) state.page = 1;

    const rawQ = state.query.trim();
    const qLower = rawQ.toLowerCase();
    const isHexLike = /^(?:0x)?[0-9a-f]{3,16}$/i.test(rawQ);
    const qCompactHex = isHexLike ? qLower.replace(/^0x/, "") : "";

    const matched = [];
    for (let i = 0; i < state.natives.length; i++) {
      const it = state.natives[i];
      if (state.selectedNs !== "ALL" && it.ns !== state.selectedNs) continue;
      if (!matchesFilter(it, state.filter)) continue;

      const score = scoreNative(it, qLower, qCompactHex);
      if (score < 0) continue;
      matched.push({ item: it, score: score });
    }

    const sortMode = state.sort;
    matched.sort(function (a, b) {
      if (sortMode === "rva") {
        return a.item.rvaNum - b.item.rvaNum || a.item.fullName.localeCompare(b.item.fullName);
      }
      if (sortMode === "hash") {
        return a.item.h.localeCompare(b.item.h);
      }
      if (sortMode === "severity") {
        const sa = a.item.severityRank;
        const sb = b.item.severityRank;
        if (sa !== sb) return sa - sb;
        return a.item.fullName.localeCompare(b.item.fullName);
      }
      // relevance / default
      if (qLower && b.score !== a.score) return b.score - a.score;
      return a.item.idx - b.item.idx;
    });

    state.filtered = matched;

    const hasActiveControls = state.selectedNs !== "ALL" || state.filter !== "all" || rawQ.length > 0 || state.sort !== "relevance";
    if (els.resetFilters) els.resetFilters.classList.toggle("hidden", !hasActiveControls);
    if (els.clearSearch) els.clearSearch.classList.toggle("hidden", rawQ.length === 0);
    if (els.mobileNsActive) els.mobileNsActive.textContent = state.selectedNs;

    renderSummary();
    renderNativeList();
    renderPagination();
  }

  function renderSummary() {
    if (!els.resultsSummary) return;
    const total = state.filtered.length;
    const nsText = state.selectedNs === "ALL" ? "all 58 namespaces" : "<code>" + escapeHtml(state.selectedNs) + "</code>";
    let extra = "";
    if (state.filter !== "all") {
      extra += " &middot; filter: <strong>" + escapeHtml(state.filter) + "</strong>";
    }
    if (state.query.trim()) {
      extra += ' &middot; query: <code>' + escapeHtml(state.query.trim()) + "</code>";
    }
    els.resultsSummary.innerHTML =
      "<strong>" + formatNumber(total) + "</strong> matching natives in " + nsText + extra;
  }

  function renderStatusChips(item) {
    const chips = [];
    if (item.f & FLAG_CRASH_HAZARD) {
      chips.push('<span class="status-chip chip-hazard">CRASH HAZARD</span>');
    } else if (item.f & FLAG_NOOP_STUB) {
      chips.push('<span class="status-chip chip-noop">NOOP / STUB</span>');
    } else if (item.p && item.p.sv >= 0) {
      const sevName = state.severities[item.p.sv];
      const meta = SEVERITY_META[sevName];
      if (meta) {
        chips.push('<span class="status-chip ' + meta.chipClass + '">' + meta.label + "</span>");
      }
    } else if (item.f & FLAG_BASELINE_CONF) {
      chips.push('<span class="status-chip chip-info">SIG CONFIRMED</span>');
    } else {
      chips.push('<span class="status-chip chip-ok">VERIFIED</span>');
    }

    if ((item.f & FLAG_CRASH_HAZARD) && (item.f & FLAG_NOOP_STUB)) {
      chips.push('<span class="status-chip chip-noop">NOOP</span>');
    }
    if (item.f & FLAG_IMPL_ALIAS) {
      chips.push('<span class="status-chip chip-alias">ALIAS</span>');
    }
    return chips.join("");
  }

  function computeVaHex(rvaNum) {
    const va = state.imageBase + BigInt(rvaNum);
    return "0x" + va.toString(16).toUpperCase();
  }

  function renderDetailCard(item) {
    const vaHex = computeVaHex(item.rvaNum);
    const cppSnippet = buildCppSnippet(item);
    const luauSnippet = buildLuauSnippet(item);
    const patch = item.p;

    let abiHtml = "";
    if (patch) {
      const isHazard = (item.f & FLAG_CRASH_HAZARD) !== 0;
      const isNoop = (item.f & FLAG_NOOP_STUB) !== 0;
      const sevKey = patch.sv >= 0 ? state.severities[patch.sv] : null;
      const sevMeta = sevKey ? SEVERITY_META[sevKey] : { label: "BASELINE CONFIRMED", chipClass: "chip-info" };
      const cats = (patch.ct || []).map(function (ci) {
        return '<span class="status-chip chip-ok">' + escapeHtml(state.categories[ci] || "") + "</span>";
      }).join("");

      abiHtml =
        '<div class="abi-panel ' + (isHazard ? "is-hazard" : (isNoop ? "is-noop" : "")) + '">' +
          '<div class="abi-panel-head">' +
            '<span class="abi-panel-title">1.0.2.1 Binary x64 Disassembly Audit</span>' +
            '<div class="abi-cats">' +
              '<span class="status-chip ' + sevMeta.chipClass + '">' + sevMeta.label + "</span>" +
              cats +
            "</div>" +
          "</div>" +
          (patch.us || patch.xs
            ? '<div class="sig-diff-grid">' +
                '<div class="sig-box">' +
                  '<span class="sig-box-label">Upstream rage.tools Signature</span>' +
                  "<code>" + escapeHtml(patch.us || "(not listed)") + "</code>" +
                "</div>" +
                '<div class="sig-box sig-verified">' +
                  '<span class="sig-box-label">Verified 1.0.2.1 x64 ABI Signature</span>' +
                  "<code>" + escapeHtml(patch.xs || "(verified)") + "</code>" +
                "</div>" +
              "</div>"
            : "") +
          (patch.nt ? '<p class="abi-note">' + escapeHtml(patch.nt) + "</p>" : "") +
        "</div>";
    } else {
      abiHtml =
        '<div class="abi-panel">' +
          '<div class="abi-panel-head">' +
            '<span class="abi-panel-title">1.0.2.1 Binary Verification</span>' +
            '<span class="status-chip chip-ok">0 Discrepancies</span>' +
          "</div>" +
          '<p class="abi-note">Embedded 64-bit hash and handler RVA verified 1:1 against <code>game_scarlett_master.exe</code> <code>.pdata</code> bounds with no ABI discrepancy flagged against <code>ragetools/vi-natives</code>.</p>' +
        "</div>";
    }

    let aliasHtml = "";
    if (item.a && item.a.peers && item.a.peers.length > 0) {
      const peerBtns = item.a.peers.map(function (peerName) {
        return '<button class="alias-peer-btn" type="button" data-jump-name="' + escapeHtml(peerName) + '">' + escapeHtml(peerName) + "</button>";
      }).join("");
      aliasHtml =
        '<div class="alias-bar">' +
          "<strong>Shared Implementation VA (" + escapeHtml(item.a.va) + "):</strong> " +
          peerBtns +
        "</div>";
    }

    const metaCards = [
      '<div class="meta-box">' +
        '<span class="meta-label">64-bit Native Hash</span>' +
        '<div class="meta-val-row">' +
          '<span class="meta-val">' + escapeHtml(item.h) + "</span>" +
          '<button class="mini-copy" type="button" data-copy-raw="' + escapeHtml(item.h) + '" data-copy-label="hash">Copy</button>' +
        "</div>" +
      "</div>",
      '<div class="meta-box">' +
        '<span class="meta-label">1.0.2.1 Handler RVA</span>' +
        '<div class="meta-val-row">' +
          '<span class="meta-val">' + escapeHtml(item.r) + "</span>" +
          '<button class="mini-copy" type="button" data-copy-raw="' + escapeHtml(item.r) + '" data-copy-label="RVA">Copy</button>' +
        "</div>" +
      "</div>",
      '<div class="meta-box">' +
        '<span class="meta-label">Handler VA (Base 0x140000000)</span>' +
        '<div class="meta-val-row">' +
          '<span class="meta-val">' + escapeHtml(vaHex) + "</span>" +
          '<button class="mini-copy" type="button" data-copy-raw="' + escapeHtml(vaHex) + '" data-copy-label="VA">Copy</button>' +
        "</div>" +
      "</div>",
    ];

    if (patch && patch.va) {
      metaCards.push(
        '<div class="meta-box">' +
          '<span class="meta-label">Target Impl VA</span>' +
          '<div class="meta-val-row">' +
            '<span class="meta-val">' + escapeHtml(patch.va) + "</span>" +
            '<button class="mini-copy" type="button" data-copy-raw="' + escapeHtml(patch.va) + '" data-copy-label="impl VA">Copy</button>' +
          "</div>" +
        "</div>"
      );
    } else {
      metaCards.push(
        '<div class="meta-box">' +
          '<span class="meta-label">Naming Tier</span>' +
          '<div class="meta-val-row">' +
            '<span class="meta-val">' + ((item.f & FLAG_OFFICIAL_NAMED) ? "Official / Corroborated" : "Community Prefixed (_)") + "</span>" +
          "</div>" +
        "</div>"
      );
    }

    return (
      '<div class="native-detail">' +
        '<div class="detail-meta-grid">' + metaCards.join("") + "</div>" +
        abiHtml +
        aliasHtml +
        '<div class="snippets-grid">' +
          '<div class="code-block">' +
            '<div class="code-head">' +
              "<span>C++20 &middot; &lt;vise_natives.hpp&gt;</span>" +
              '<button class="copy-code-btn" type="button" data-copy-snippet="cpp" data-native-hash="' + escapeHtml(item.h) + '">Copy C++20</button>' +
            "</div>" +
            "<pre><code>" + escapeHtml(cppSnippet) + "</code></pre>" +
          "</div>" +
          '<div class="code-block">' +
            '<div class="code-head">' +
              "<span>Luau &middot; vise.native.call</span>" +
              '<button class="copy-code-btn" type="button" data-copy-snippet="luau" data-native-hash="' + escapeHtml(item.h) + '">Copy Luau</button>' +
            "</div>" +
            "<pre><code>" + escapeHtml(luauSnippet) + "</code></pre>" +
          "</div>" +
        "</div>" +
        '<div class="detail-footer-actions">' +
          '<span>Namespace: <code>' + escapeHtml(item.ns) + "</code>" +
            (patch && patch.uc ? " &middot; Upstream: <code>" + escapeHtml(patch.uc) + "</code>" : "") +
          "</span>" +
          '<div class="detail-footer-links">' +
            '<button class="mini-copy" type="button" data-copy-permalink="' + escapeHtml(item.h) + '">Copy Native Link</button>' +
            '<a href="https://rage.tools/#/gta6/natives" target="_blank" rel="noopener noreferrer">Open rage.tools &nearr;</a>' +
          "</div>" +
        "</div>" +
      "</div>"
    );
  }

  function renderNativeList() {
    if (!els.nativeList) return;
    const total = state.filtered.length;

    if (total === 0) {
      let emptyTitle = "No matching natives found";
      let emptyBody = "Try broadening your search query, switching namespaces, or resetting active filters.";
      if (state.filter === "unnamed" && !state.query.trim()) {
        emptyTitle = "0 raw unnamed _0x natives remaining in 1.0.2.1";
        emptyBody = "All 6,829 binary-verified 1.0.2.1 natives have canonical or community-estimated names synced with ragetools/vi-natives (1,775 official + 5,054 community '_' prefixed).";
      }
      els.nativeList.innerHTML =
        '<div class="empty-state">' +
          "<h3>" + escapeHtml(emptyTitle) + "</h3>" +
          "<p>" + escapeHtml(emptyBody) + "</p>" +
          '<button class="btn btn-secondary btn-sm" type="button" id="empty-reset-btn">Show All Natives</button>' +
        "</div>";
      const emptyBtn = document.getElementById("empty-reset-btn");
      if (emptyBtn) {
        emptyBtn.addEventListener("click", resetAllFilters);
      }
      return;
    }

    const totalPages = Math.max(1, Math.ceil(total / PAGE_SIZE));
    if (state.page > totalPages) state.page = totalPages;

    const start = (state.page - 1) * PAGE_SIZE;
    const end = Math.min(total, start + PAGE_SIZE);
    const rawQ = state.query.trim();

    const htmlParts = [];
    for (let i = start; i < end; i++) {
      const item = state.filtered[i].item;
      const expanded = state.expandedHash === item.h;
      const isCommunity = (item.f & FLAG_OFFICIAL_NAMED) === 0;

      htmlParts.push(
        '<div class="native-item' + (expanded ? " expanded" : "") + '" role="listitem" data-hash="' + escapeHtml(item.h) + '">' +
          '<button class="native-row" type="button" aria-expanded="' + (expanded ? "true" : "false") + '" data-toggle-hash="' + escapeHtml(item.h) + '">' +
            '<span class="native-name-col">' +
              '<span class="chevron" aria-hidden="true">&#9656;</span>' +
              '<span class="native-fullname">' +
                '<span class="native-ns">' + escapeHtml(item.ns) + "::</span>" +
                '<span class="native-sym' + (isCommunity ? " is-community" : "") + '">' + highlightMatch(item.sym, rawQ) + "</span>" +
              "</span>" +
            "</span>" +
            '<span class="native-badges">' + renderStatusChips(item) + "</span>" +
            '<span class="mono-cell">' + escapeHtml(item.h) + "</span>" +
            '<span class="mono-cell rva">' + escapeHtml(item.r) + "</span>" +
          "</button>" +
          (expanded ? renderDetailCard(item) : "") +
        "</div>"
      );
    }

    els.nativeList.innerHTML = htmlParts.join("");
  }

  function renderPagination() {
    if (!els.paginationInfo || !els.paginationControls) return;
    const total = state.filtered.length;
    if (total === 0) {
      els.paginationInfo.textContent = "Showing 0 of 0";
      els.paginationControls.innerHTML = "";
      return;
    }

    const totalPages = Math.max(1, Math.ceil(total / PAGE_SIZE));
    const start = (state.page - 1) * PAGE_SIZE + 1;
    const end = Math.min(total, state.page * PAGE_SIZE);
    els.paginationInfo.textContent =
      "Showing " + formatNumber(start) + "\u2013" + formatNumber(end) + " of " + formatNumber(total) +
      " (Page " + state.page + " / " + totalPages + ")";

    if (totalPages <= 1) {
      els.paginationControls.innerHTML = "";
      return;
    }

    const buttons = [];
    buttons.push('<button class="page-btn" type="button" data-page="' + (state.page - 1) + '"' + (state.page <= 1 ? " disabled" : "") + ">&larr; Prev</button>");

    const pages = new Set([1, totalPages, state.page, state.page - 1, state.page + 1]);
    if (state.page <= 3) {
      pages.add(2);
      pages.add(3);
      pages.add(4);
    }
    if (state.page >= totalPages - 2) {
      pages.add(totalPages - 1);
      pages.add(totalPages - 2);
      pages.add(totalPages - 3);
    }

    const sortedPages = Array.from(pages)
      .filter(function (p) { return p >= 1 && p <= totalPages; })
      .sort(function (a, b) { return a - b; });

    let prev = 0;
    sortedPages.forEach(function (p) {
      if (prev && p - prev > 1) {
        buttons.push('<span class="page-ellipsis">&hellip;</span>');
      }
      buttons.push(
        '<button class="page-btn' + (p === state.page ? " active" : "") + '" type="button" data-page="' + p + '">' + p + "</button>"
      );
      prev = p;
    });

    buttons.push('<button class="page-btn" type="button" data-page="' + (state.page + 1) + '"' + (state.page >= totalPages ? " disabled" : "") + ">Next &rarr;</button>");
    els.paginationControls.innerHTML = buttons.join("");
  }

  function renderNamespaceSidebar() {
    if (!els.nsList) return;
    const q = state.nsQuery.trim().toLowerCase();
    const parts = [];

    if (!q || "all".includes(q)) {
      parts.push(
        '<button class="ns-item' + (state.selectedNs === "ALL" ? " active" : "") + '" type="button" role="option" aria-selected="' + (state.selectedNs === "ALL" ? "true" : "false") + '" data-ns="ALL">' +
          '<span class="ns-item-left"><span class="ns-item-name">ALL NAMESPACES</span></span>' +
          '<span class="ns-count">' + formatNumber(state.natives.length) + "</span>" +
        "</button>"
      );
    }

    for (let i = 0; i < state.namespaces.length; i++) {
      const ns = state.namespaces[i];
      if (q && !ns.n.toLowerCase().includes(q)) continue;
      const active = state.selectedNs === ns.n;
      let dot = "";
      if (ns.h > 0) {
        dot = '<span class="ns-dot ns-dot-hazard" title="' + ns.h + ' crash hazards"></span>';
      } else if (ns.p > 0) {
        dot = '<span class="ns-dot ns-dot-abi" title="' + ns.p + ' ABI diffs"></span>';
      }
      parts.push(
        '<button class="ns-item' + (active ? " active" : "") + '" type="button" role="option" aria-selected="' + (active ? "true" : "false") + '" data-ns="' + escapeHtml(ns.n) + '">' +
          '<span class="ns-item-left">' + dot + '<span class="ns-item-name">' + escapeHtml(ns.n) + "</span></span>" +
          '<span class="ns-count">' + formatNumber(ns.c) + "</span>" +
        "</button>"
      );
    }

    els.nsList.innerHTML = parts.join("") || '<div class="loading-placeholder">No matching namespaces</div>';
  }

  function resetAllFilters() {
    state.selectedNs = "ALL";
    state.filter = "all";
    state.query = "";
    state.sort = "relevance";
    state.page = 1;
    if (els.nativeSearch) els.nativeSearch.value = "";
    if (els.sortSelect) els.sortSelect.value = "relevance";
    document.querySelectorAll(".filter-pill").forEach(function (p) {
      p.classList.toggle("active", p.getAttribute("data-filter") === "all");
    });
    renderNamespaceSidebar();
    updatePillCounts();
    applyFiltersAndRender(true);
  }

  function jumpToNative(item) {
    if (!item) return;
    state.selectedNs = item.ns;
    state.filter = "all";
    state.query = item.sym;
    state.expandedHash = item.h;
    if (els.nativeSearch) els.nativeSearch.value = item.sym;
    document.querySelectorAll(".filter-pill").forEach(function (p) {
      p.classList.toggle("active", p.getAttribute("data-filter") === "all");
    });
    renderNamespaceSidebar();
    updatePillCounts();
    applyFiltersAndRender(true);
    const el = document.querySelector('.native-item[data-hash="' + item.h + '"]');
    if (el) el.scrollIntoView({ behavior: "smooth", block: "center" });
  }

  function buildCurrentPermalink(specificHash) {
    const url = new URL(window.location.href);
    if (specificHash) {
      url.hash = "native=" + encodeURIComponent(specificHash);
      return url.toString();
    }
    const params = new URLSearchParams();
    if (state.selectedNs !== "ALL") params.set("ns", state.selectedNs);
    if (state.filter !== "all") params.set("filter", state.filter);
    if (state.query.trim()) params.set("q", state.query.trim());
    const qs = params.toString();
    url.hash = qs ? "natives?" + qs : "natives";
    return url.toString();
  }

  function applyHashFromUrl() {
    const rawHash = window.location.hash.replace(/^#/, "");
    if (!rawHash) return;

    if (rawHash.startsWith("native=")) {
      const targetHash = decodeURIComponent(rawHash.slice("native=".length)).toUpperCase();
      const item = state.byHash.get(targetHash);
      if (item) {
        jumpToNative(item);
        const section = document.getElementById("natives");
        if (section) section.scrollIntoView({ behavior: "smooth" });
      }
      return;
    }

    if (rawHash.startsWith("natives?")) {
      const params = new URLSearchParams(rawHash.slice("natives?".length));
      const ns = params.get("ns");
      const filter = params.get("filter");
      const q = params.get("q");
      if (ns && state.namespaces.some(function (n) { return n.n === ns; })) {
        state.selectedNs = ns;
      }
      if (filter && ["all", "named", "community", "unnamed", "abi", "noop", "hazard", "alias"].includes(filter)) {
        state.filter = filter;
        document.querySelectorAll(".filter-pill").forEach(function (p) {
          p.classList.toggle("active", p.getAttribute("data-filter") === filter);
        });
      }
      if (q) {
        state.query = q;
        if (els.nativeSearch) els.nativeSearch.value = q;
      }
      renderNamespaceSidebar();
      updatePillCounts();
      applyFiltersAndRender(true);
    }
  }

  /* ---------- Event Wiring ---------- */

  function initBrowserEvents() {
    let searchTimer = null;

    if (els.nativeSearch) {
      els.nativeSearch.addEventListener("input", function () {
        state.query = els.nativeSearch.value;
        clearTimeout(searchTimer);
        searchTimer = setTimeout(function () {
          applyFiltersAndRender(true);
        }, 45);
      });
    }

    if (els.clearSearch) {
      els.clearSearch.addEventListener("click", function () {
        state.query = "";
        if (els.nativeSearch) {
          els.nativeSearch.value = "";
          els.nativeSearch.focus();
        }
        applyFiltersAndRender(true);
      });
    }

    if (els.nsSearch) {
      els.nsSearch.addEventListener("input", function () {
        state.nsQuery = els.nsSearch.value;
        renderNamespaceSidebar();
      });
    }

    if (els.nsList) {
      els.nsList.addEventListener("click", function (ev) {
        const btn = ev.target.closest(".ns-item[data-ns]");
        if (!btn) return;
        const ns = btn.getAttribute("data-ns");
        if (!ns || ns === state.selectedNs) return;
        state.selectedNs = ns;
        renderNamespaceSidebar();
        updatePillCounts();
        applyFiltersAndRender(true);
        if (els.nsSidebar) els.nsSidebar.classList.remove("open");
      });
    }

    if (els.toggleNsDrawer && els.nsSidebar) {
      els.toggleNsDrawer.addEventListener("click", function () {
        els.nsSidebar.classList.toggle("open");
      });
    }

    if (els.filterPills) {
      els.filterPills.addEventListener("click", function (ev) {
        const pill = ev.target.closest(".filter-pill[data-filter]");
        if (!pill) return;
        const nextFilter = pill.getAttribute("data-filter");
        if (!nextFilter) return;
        state.filter = nextFilter;
        els.filterPills.querySelectorAll(".filter-pill").forEach(function (p) {
          p.classList.toggle("active", p === pill);
        });
        applyFiltersAndRender(true);
      });
    }

    if (els.sortSelect) {
      els.sortSelect.addEventListener("change", function () {
        state.sort = els.sortSelect.value;
        applyFiltersAndRender(true);
      });
    }

    if (els.resetFilters) {
      els.resetFilters.addEventListener("click", resetAllFilters);
    }

    if (els.copyFilterLink) {
      els.copyFilterLink.addEventListener("click", function () {
        copyText(buildCurrentPermalink(null), "filter permalink");
      });
    }

    if (els.nativeList) {
      els.nativeList.addEventListener("click", function (ev) {
        const copyRawBtn = ev.target.closest("[data-copy-raw]");
        if (copyRawBtn) {
          ev.stopPropagation();
          copyText(copyRawBtn.getAttribute("data-copy-raw"), copyRawBtn.getAttribute("data-copy-label"));
          return;
        }

        const copySnipBtn = ev.target.closest("[data-copy-snippet]");
        if (copySnipBtn) {
          ev.stopPropagation();
          const kind = copySnipBtn.getAttribute("data-copy-snippet");
          const h = copySnipBtn.getAttribute("data-native-hash");
          const item = state.byHash.get(h);
          if (item) {
            const text = kind === "cpp" ? buildCppSnippet(item) : buildLuauSnippet(item);
            copyText(text, kind === "cpp" ? "C++20 snippet" : "Luau snippet");
          }
          return;
        }

        const copyPermBtn = ev.target.closest("[data-copy-permalink]");
        if (copyPermBtn) {
          ev.stopPropagation();
          copyText(buildCurrentPermalink(copyPermBtn.getAttribute("data-copy-permalink")), "native link");
          return;
        }

        const jumpBtn = ev.target.closest("[data-jump-name]");
        if (jumpBtn) {
          ev.stopPropagation();
          const peer = state.byFullName.get(jumpBtn.getAttribute("data-jump-name"));
          if (peer) jumpToNative(peer);
          return;
        }

        const toggleBtn = ev.target.closest("[data-toggle-hash]");
        if (toggleBtn) {
          const hash = toggleBtn.getAttribute("data-toggle-hash");
          state.expandedHash = state.expandedHash === hash ? null : hash;
          renderNativeList();
        }
      });
    }

    if (els.paginationControls) {
      els.paginationControls.addEventListener("click", function (ev) {
        const btn = ev.target.closest(".page-btn[data-page]");
        if (!btn || btn.disabled) return;
        const nextPage = parseInt(btn.getAttribute("data-page"), 10);
        if (!Number.isFinite(nextPage) || nextPage < 1) return;
        state.page = nextPage;
        renderNativeList();
        renderPagination();
        const shell = document.getElementById("browser-shell");
        if (shell) shell.scrollIntoView({ behavior: "smooth", block: "start" });
      });
    }

    // Keyboard shortcut: '/' focuses native search
    document.addEventListener("keydown", function (ev) {
      const tag = document.activeElement ? document.activeElement.tagName : "";
      const typing = tag === "INPUT" || tag === "TEXTAREA" || tag === "SELECT";
      if (ev.key === "/" && !typing && !ev.ctrlKey && !ev.metaKey && !ev.altKey) {
        ev.preventDefault();
        if (els.nativeSearch) {
          els.nativeSearch.focus();
          els.nativeSearch.select();
          const section = document.getElementById("natives");
          if (section) section.scrollIntoView({ behavior: "smooth", block: "start" });
        }
      } else if (ev.key === "Escape" && document.activeElement === els.nativeSearch && els.nativeSearch.value) {
        state.query = "";
        els.nativeSearch.value = "";
        applyFiltersAndRender(true);
      }
    });

    window.addEventListener("hashchange", applyHashFromUrl);
  }

  /* ---------- Data Boot ---------- */

  async function loadNativeIndex() {
    try {
      const resp = await fetch("data/natives-index.json", { cache: "default" });
      if (!resp.ok) {
        throw new Error("HTTP " + resp.status);
      }
      const data = await resp.json();
      state.data = data;
      state.namespaces = data.namespaces || [];
      state.severities = data.severities || [];
      state.categories = data.categories || [];
      if (data.image_base) {
        try {
          state.imageBase = BigInt(data.image_base);
        } catch (_e) {
          state.imageBase = 0x140000000n;
        }
      }

      const stats = data.stats || {};
      if (els.statTotal && stats.total) els.statTotal.textContent = formatNumber(stats.total);
      if (els.statNamespaces && stats.namespaces) els.statNamespaces.textContent = formatNumber(stats.namespaces);
      if (els.statPatches && stats.abi_patches) els.statPatches.textContent = formatNumber(stats.abi_patches);
      if (els.statHazards && stats.crash_hazards) els.statHazards.textContent = formatNumber(stats.crash_hazards);
      if (els.statNoops && stats.noops) els.statNoops.textContent = formatNumber(stats.noops);

      const nsNames = state.namespaces.map(function (x) { return x.n; });
      const raw = data.natives || [];
      const hydrated = new Array(raw.length);

      for (let i = 0; i < raw.length; i++) {
        const entry = raw[i];
        const ns = nsNames[entry.i] || "UNKNOWN";
        const sym = entry.s;
        const fullName = ns + "::" + sym;
        const h = entry.h;
        const r = entry.r;
        const rvaNum = parseInt(r, 16) || 0;
        const p = entry.p || null;

        let severityRank = 99;
        if (entry.f & FLAG_CRASH_HAZARD) {
          severityRank = 0;
        } else if (p && p.sv >= 0) {
          const sevKey = state.severities[p.sv];
          severityRank = SEVERITY_META[sevKey] ? SEVERITY_META[sevKey].rank + 1 : 5;
        } else if (entry.f & FLAG_IMPL_ALIAS) {
          severityRank = 6;
        }

        let patchBlob = "";
        if (p) {
          const catNames = (p.ct || []).map(function (ci) { return state.categories[ci] || ""; }).join(" ");
          patchBlob = [p.nt || "", p.xs || "", p.us || "", catNames, p.uc || ""].join(" ").toLowerCase();
        }

        const item = {
          idx: i,
          ns: ns,
          sym: sym,
          fullName: fullName,
          fullLower: fullName.toLowerCase(),
          symLower: sym.toLowerCase(),
          h: h,
          hashLower: h.toLowerCase(),
          hashBare: h.slice(2).toLowerCase(),
          r: r,
          rvaLower: r.toLowerCase(),
          rvaBare: r.slice(2).toLowerCase(),
          rvaNum: rvaNum,
          f: entry.f,
          p: p,
          a: entry.a || null,
          severityRank: severityRank,
          patchBlob: patchBlob,
          searchBlob: (fullName + " " + h + " " + r + " " + patchBlob).toLowerCase(),
        };

        hydrated[i] = item;
        state.byHash.set(h, item);
        state.byFullName.set(fullName, item);
      }

      state.natives = hydrated;
      renderNamespaceSidebar();
      updatePillCounts();
      applyFiltersAndRender(true);
      applyHashFromUrl();
    } catch (err) {
      if (els.nativeList) {
        els.nativeList.innerHTML =
          '<div class="empty-state">' +
            "<h3>Failed to load 1.0.2.1 native database</h3>" +
            "<p>Could not fetch <code>data/natives-index.json</code> (" + escapeHtml(err.message) + "). If opening locally via <code>file://</code>, serve <code>site/</code> with <code>python -m http.server -d site</code>.</p>" +
          "</div>";
      }
      if (els.resultsSummary) {
        els.resultsSummary.textContent = "Unable to load native index.";
      }
    }
  }

  initTheme();
  initTabs();
  initLightbox();
  initBrowserEvents();
  loadNativeIndex();
})();
