/* nowtheme.js — Now 앱이 내보내는 웹 페이지의 테마 (THEMES.md). 자동 · 심플 · 플러스(사용자 팔레트) · 클로드 에디션.
   쓰는 법: <link rel="stylesheet" href="nowtheme.css"><script src="nowtheme.js"></script>
            NowTheme.init({brand:'#2B8A6E', lang:'ko'});  NowTheme.picker(document.querySelector('#look'));
   색 계산은 NowKit/Themes/cs/NowPalette.cs 와 똑같다 (test/vectors.json 으로 확인). 밖으로 보내는 것 없음, 저장은 이 브라우저의 localStorage 뿐. */
(function (root, make) { var api = make(root); if (typeof module === 'object' && module.exports) module.exports = api; else root.NowTheme = api; })(typeof window !== 'undefined' ? window : globalThis, function (root) {
  'use strict';
  var ROLES = ['window', 'surface', 'surface2', 'line', 'text', 'sub', 'accent', 'onAccent', 'accent2', 'good', 'warn', 'danger'];
  var W = 0, S = 1, S2 = 2, LN = 3, TX = 4, SB = 5, AC = 6, OA = 7, A2 = 8, GD = 9, WN = 10, DG = 11;

  // ── 색 (0xRRGGBB) ──
  function hex(c) { return '#' + (c & 0xFFFFFF).toString(16).toUpperCase().padStart(6, '0'); }
  function unhex(s) { return parseInt(String(s).replace('#', ''), 16); }
  function lin(v) { var c = v / 255; return c <= 0.04045 ? c / 12.92 : Math.pow((c + 0.055) / 1.055, 2.4); }
  function gam(c) { return c <= 0.0031308 ? 12.92 * c : 1.055 * Math.pow(c, 1 / 2.4) - 0.055; }
  function cbrt(x) { return x < 0 ? -Math.pow(-x, 1 / 3) : Math.pow(x, 1 / 3); }
  function toLab(rgb) {
    var r = lin(rgb >> 16 & 255), g = lin(rgb >> 8 & 255), b = lin(rgb & 255);
    var l = cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b), m = cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b), s = cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
    return [0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s, 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s, 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s];
  }
  function toLch(rgb) { var q = toLab(rgb), c = Math.sqrt(q[1] * q[1] + q[2] * q[2]), h = c < 0.0005 ? 0 : Math.atan2(q[2], q[1]) * 180 / Math.PI; return [q[0], c, h < 0 ? h + 360 : h]; }
  function byte(v) { return Math.floor(gam(Math.max(0, Math.min(1, v))) * 255 + 0.5); }
  function labRgb(L, a, b) {
    var l = L + 0.3963377774 * a + 0.2158037573 * b, m = L - 0.1055613458 * a - 0.0638541728 * b, s = L - 0.0894841775 * a - 1.2914855480 * b; l = l * l * l; m = m * m * m; s = s * s * s;
    var r = 4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s, g = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s, bl = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s, e = 0.0005;
    return { ok: r >= -e && g >= -e && bl >= -e && r <= 1 + e && g <= 1 + e && bl <= 1 + e, rgb: byte(r) << 16 | byte(g) << 8 | byte(bl) };
  }
  function fromLch(L, c, h) {
    L = Math.max(0, Math.min(1, L)); var x = Math.cos(h * Math.PI / 180), y = Math.sin(h * Math.PI / 180), q = labRgb(L, c * x, c * y); if (q.ok) return q.rgb;
    var lo = 0, hi = c; for (var i = 0; i < 16; i++) { var mid = (lo + hi) / 2; if (labRgb(L, mid * x, mid * y).ok) lo = mid; else hi = mid; } return labRgb(L, lo * x, lo * y).rgb;
  }
  function mix(a, b, t) { function m(sh) { var p = a >> sh & 255, q = b >> sh & 255; return Math.floor(p + (q - p) * t + 0.5); } return m(16) << 16 | m(8) << 8 | m(0); }
  function lum(c) { return 0.2126 * lin(c >> 16 & 255) + 0.7152 * lin(c >> 8 & 255) + 0.0722 * lin(c & 255); }
  function contrast(a, b) { var x = lum(a), y = lum(b); return x < y ? (y + 0.05) / (x + 0.05) : (x + 0.05) / (y + 0.05); }
  function minC(fg, bgs) { return Math.min.apply(null, bgs.map(function (b) { return contrast(fg, b); })); }
  function push(fg, min, dir, bgs) { if (minC(fg, bgs) >= min) return fg; var q = toLch(fg); for (var i = 1; i <= 100; i++) { var l = q[0] + dir * 0.01 * i; if (l <= 0 || l >= 1) break; var v = fromLch(l, q[1], q[2]); if (minC(v, bgs) >= min) return v; } return dir > 0 ? 0xFFFFFF : 0; }
  function isLight(bg) { return contrast(0, bg) >= contrast(0xFFFFFF, bg); }

  // ── 팔레트 {id,name,en,dark,c[12],radius,density,gradient,fontScale} ──
  function palette(o) { return Object.assign({ id: '', name: '', en: null, dark: false, c: [], radius: 8, density: 1, gradient: false, fontScale: 100 }, o); }
  function copy(p) { var q = palette(p); q.c = p.c.slice(); return q; }
  function sameLook(a, b) { return !!a && !!b && a.dark === b.dark && a.radius === b.radius && a.density === b.density && a.gradient === b.gradient && a.fontScale === b.fontScale && a.c.join() === b.c.join(); }
  var RULES = [[TX, W, 4.5], [TX, S, 4.5], [TX, S2, 4.5], [SB, W, 4.5], [SB, S, 4.5], [SB, S2, 4.5], [OA, AC, 4.5], [AC, W, 3], [AC, S, 3], [A2, W, 3], [A2, S, 3], [GD, W, 4.5], [GD, S, 4.5], [WN, W, 4.5], [WN, S, 4.5], [DG, W, 4.5], [DG, S, 4.5]];
  function issues(p) { var r = RULES.map(function (x) { return { fore: x[0], back: x[1], ratio: contrast(p.c[x[0]], p.c[x[1]]), need: x[2] }; }); if (p.gradient) r.push({ fore: OA, back: A2, ratio: contrast(p.c[OA], p.c[A2]), need: 4.5 }); return r.filter(function (x) { return x.ratio < x.need; }); }
  function fixed(src) {
    var p = copy(src), c = p.c; if (!issues(p).length) return p; var light = isLight(c[W]), dir = light ? -1 : 1, ink = light ? 0 : 0xFFFFFF;
    [W, S, S2].forEach(function (r) { if (contrast(ink, c[r]) < 6) c[r] = push(c[r], 6, -dir, [ink]); });
    var all = [c[W], c[S], c[S2]], two = [c[W], c[S]];
    c[TX] = push(c[TX], 4.5, dir, all); c[SB] = push(c[SB], 4.5, dir, all); c[AC] = push(c[AC], 3, dir, two); c[A2] = push(c[A2], 3, dir, two); c[GD] = push(c[GD], 4.5, dir, two); c[WN] = push(c[WN], 4.5, dir, two); c[DG] = push(c[DG], 4.5, dir, two);
    var f = p.gradient ? [c[AC], c[A2]] : [c[AC]];
    if (minC(c[OA], f) < 4.5) {
      c[OA] = push(c[OA], 4.5, minC(0, f) >= minC(0xFFFFFF, f) ? -1 : 1, f);
      if (p.gradient && minC(c[OA], f) < 4.5) { c[OA] = contrast(0, c[AC]) >= contrast(0xFFFFFF, c[AC]) ? 0 : 0xFFFFFF; for (var i = 1; i <= 20 && contrast(c[OA], c[A2]) < 4.5; i++) c[A2] = mix(c[A2], c[AC], i / 20); }
    }
    return p;
  }
  function safe(p) { return minC(p.c[TX], [p.c[W], p.c[S], p.c[S2]]) < 3 || contrast(p.c[OA], p.c[AC]) < 2 ? fixed(p) : p; }
  function fromColor(rgb, dark, tint, shift) {
    if (tint === undefined) tint = 0.35; if (shift === undefined) shift = 60; var q = toLch(rgb), L = q[0], c = q[1], h = q[2], k = c < 0.02 ? 0 : Math.max(0, Math.min(1, tint)), o = [];
    if (dark) { o[W] = fromLch(0.165, 0.045 * k, h); o[S] = fromLch(0.215, 0.05 * k, h); o[S2] = fromLch(0.265, 0.055 * k, h); o[LN] = fromLch(0.345, 0.055 * k, h); o[TX] = fromLch(0.945, 0.02 * k, h); o[SB] = fromLch(0.735, 0.045 * k, h); o[AC] = fromLch(Math.max(0.66, Math.min(0.86, L)), c, h); o[A2] = fromLch(0.78, Math.min(c, 0.14), h + shift); o[GD] = fromLch(0.77, 0.14, 150); o[WN] = fromLch(0.82, 0.13, 80); o[DG] = fromLch(0.72, 0.16, 20); }
    else { o[W] = fromLch(0.968, 0.03 * k, h); o[S] = fromLch(0.993, 0.01 * k, h); o[S2] = fromLch(0.935, 0.045 * k, h); o[LN] = fromLch(0.875, 0.055 * k, h); o[TX] = fromLch(0.225, 0.035 * k, h); o[SB] = fromLch(0.475, 0.05 * k, h); o[AC] = fromLch(Math.max(0.38, Math.min(0.62, L)), c, h); o[A2] = fromLch(0.52, Math.min(c, 0.13), h + shift); o[GD] = fromLch(0.50, 0.13, 150); o[WN] = fromLch(0.52, 0.11, 75); o[DG] = fromLch(0.51, 0.18, 24); }
    o[OA] = contrast(0xFFFFFF, o[AC]) >= 4.5 ? 0xFFFFFF : fromLch(0.2, Math.min(c, 0.04), h);
    return fixed(palette({ dark: !!dark, c: o }));
  }
  function random(seed, dark) {
    var x = (Math.imul(seed, 2654435761) + 0x9E3779B9) >>> 0; function N() { x = (x ^ x << 13) >>> 0; x = (x ^ x >>> 17) >>> 0; x = (x ^ x << 5) >>> 0; return x / 4294967296; }
    var h = N() * 360, c = 0.05 + N() * 0.17, l = 0.45 + N() * 0.35, a = N(), t = a * N() * 1.1, sh = [30, 60, 120, 150, 180, 210, 300, 330][Math.floor(N() * 8) & 7], p = fromColor(fromLch(l, c, h), dark, t, sh);
    p.radius = [0, 4, 6, 8, 8, 10, 12, 16][Math.floor(N() * 8) & 7]; p.gradient = N() < 0.3; return fixed(p);
  }
  function dominant(px, n) {
    n = n || 6; var b = new Map(); px.forEach(function (p) { var r = p >> 16 & 255, g = p >> 8 & 255, bl = p & 255, k = (r >> 4) << 8 | (g >> 4) << 4 | bl >> 4, e = b.get(k); if (!e) b.set(k, e = [0, 0, 0, 0]); e[0]++; e[1] += r; e[2] += g; e[3] += bl; });
    var cand = Array.from(b.values()).map(function (e) { var q = e[0], d = Math.trunc(q / 2), rgb = Math.trunc((e[1] + d) / q) << 16 | Math.trunc((e[2] + d) / q) << 8 | Math.trunc((e[3] + d) / q), l = toLch(rgb); return [Math.sqrt(q / px.length) * (0.03 + l[1]) * (l[0] < 0.2 || l[0] > 0.95 ? 0.3 : 1), rgb]; }).sort(function (x, y) { return y[0] - x[0] || x[1] - y[1]; });
    var res = []; for (var i = 0; i < cand.length && res.length < n; i++) { var q = toLab(cand[i][1]); if (!res.some(function (o) { var z = toLab(o); return Math.sqrt((q[0] - z[0]) * (q[0] - z[0]) + 4 * ((q[1] - z[1]) * (q[1] - z[1]) + (q[2] - z[2]) * (q[2] - z[2]))) < 0.16; })) res.push(cand[i][1]); } return res;
  }

  // ── 공유 코드 ──
  function cleanName(s) { s = String(s == null ? '' : s).replace(/[\u0000-\u001F\u007F-\u009F\u2028\u2029\u202A-\u202E\u2066-\u2069]/g, '').trim(); if (s.length > 40) s = s.slice(0, /[\uD800-\uDBFF]/.test(s[39]) ? 39 : 40).trim(); return s; }
  function toJson(p) { return '{"v":1,"n":' + JSON.stringify(cleanName(p.name)) + ',"d":' + !!p.dark + ',"c":[' + p.c.map(function (c) { return '"' + hex(c) + '"'; }).join(',') + '],"r":' + p.radius + ',"g":' + (p.gradient ? 1 : 0) + ',"m":' + p.density + (p.fontScale !== 100 ? ',"f":' + p.fontScale : '') + '}'; }
  function toCode(p) { var b = new TextEncoder().encode(toJson(p)), s = ''; b.forEach(function (x) { s += String.fromCharCode(x); }); return 'NOWP1.' + btoa(s).replace(/=+$/, '').replace(/\+/g, '-').replace(/\//g, '_'); }
  function depth(s) { var d = 0, m = 0, q = false; for (var i = 0; i < s.length; i++) { var c = s[i]; if (q) { if (c === '\\') i++; else if (c === '"') q = false; } else if (c === '"') q = true; else if (c === '[' || c === '{') m = Math.max(m, ++d); else if (c === ']' || c === '}') d--; } return m; }
  function fromObj(o) {
    if (!o || typeof o !== 'object' || Array.isArray(o) || o.v !== 1 || typeof o.d !== 'boolean' || !Array.isArray(o.c) || o.c.length !== 12) return null;
    if (!o.c.every(function (x) { return typeof x === 'string' && /^#[0-9A-Fa-f]{6}$/.test(x); })) return null;
    function int(k, lo, hi, def) { if (!(k in o)) return def; var z = o[k]; return typeof z === 'number' && Number.isInteger(z) && z >= lo && z <= hi ? z : null; }
    var r = int('r', 0, 20, 8), g = int('g', 0, 1, 0), m = int('m', 0, 2, 1), f = int('f', 80, 150, 100); if (r === null || g === null || m === null || f === null) return null;
    return palette({ dark: o.d, name: cleanName(typeof o.n === 'string' ? o.n : ''), c: o.c.map(unhex), radius: r, gradient: g === 1, density: m, fontScale: f, id: typeof o.id === 'string' && /^[a-z0-9]{4,16}$/.test(o.id) ? o.id : '' });
  }
  function fromCode(s) {
    if (!s || s.length > 20000) return null; var i = s.indexOf('NOWP1.'); if (i < 0) return null; var m = /^[A-Za-z0-9_\-\r\n]*/.exec(s.slice(i + 6))[0].replace(/[\r\n]/g, ''); if (m.length < 40 || m.length > 1200) return null;
    try { var b = atob(m.replace(/-/g, '+').replace(/_/g, '/')), u = new Uint8Array(b.length); for (var k = 0; k < b.length; k++) u[k] = b.charCodeAt(k); var j = new TextDecoder('utf-8', { fatal: true }).decode(u); if (depth(j) > 9) return null; return fromObj(JSON.parse(j)); } catch (e) { return null; }
  }
  var PRESETS = [
    ['l1', '먹', 'Ink', 0, 6, 0, 'F7F7F5 FFFFFF EDEDEA D8D8D3 1A1A18 5E5E59 2B2B28 FFFFFF 6B6B64 2F6B3A 7A5A00 A62B2B'],
    ['l2', '살구', 'Apricot', 0, 12, 0, 'FFF6EE FFFDFA FBE8D8 EFD2BA 3A2417 7A5641 C2521B FFFFFF 9A6A00 3E7032 8A5A00 B3261E'],
    ['l3', '새벽', 'Daybreak', 0, 8, 0, 'F1F6FB FFFFFF E1ECF6 C7D8E8 13253A 4B6179 1F6FB8 FFFFFF 5A6BC0 1E7150 865800 B42C3F'],
    ['l4', '또렷', 'Sharp', 0, 4, 0, 'FFFFFF FFFFFF EFEFEF 5A5A5A 000000 2E2E2E 0033CC FFFFFF 7A00B8 005C1F 6B4300 B00000'],
    ['l5', '누구나', 'For every eye', 0, 8, 0, 'F7F8FA FFFFFF E9ECF1 CFD5DE 16202C 4F5B69 005F99 FFFFFF B34E00 00705A 805900 A83E00'],
    ['l6', '솜사탕', 'Cotton candy', 0, 16, 1, 'FFF5FB FFFFFF F3E9FF E4D3F2 38264A 715B87 B43C8C FFFFFF 5E5FC9 2D7560 8D5A14 BD2A4E'],
    ['l7', '형광펜', 'Highlighter', 0, 6, 0, 'FAFBF2 FFFFFF EFF5CF D7E29A 1C2107 565F33 5E7D00 FFFFFF C21F73 2C7223 8A5A00 BA2323'],
    ['l8', '신문', 'Newsprint', 0, 0, 0, 'EFEDE8 F8F7F3 E2DFD8 BDB9AF 171614 54514A 7A1F1F FFFFFF 3F4C5C 35603A 735300 96231F'],
    ['l9', '숲', 'Forest', 0, 10, 0, 'F1F6EF FCFEFB DFEBDA C2D6BB 18291A 4B634C 2F6B3C FFFFFF 7C5B1E 21704A 7D5C00 A83A2A'],
    ['l10', '바다', 'Ocean', 0, 10, 1, 'EDF7F8 FBFFFF D6ECEF B4D6DB 0C2A31 3F626A 006D7F FFFFFF 2A62B8 1B7150 835A00 B0353B'],
    ['l11', '노을', 'Sunset', 0, 14, 1, 'FFF4F0 FFFCFA FFE3D8 F5C9B8 3C1B22 80505A C43E32 FFFFFF 9B3FA0 4A6D1F 915600 B41F3C'],
    ['l12', '벚꽃', 'Sakura', 0, 16, 0, 'FFF6F7 FFFFFF FDE6EA F2CBD3 3B2129 7C5862 BE3F66 FFFFFF 557A3C 3F7336 8C5A12 B3261E'],
    ['d1', '먹물', 'Ink wash', 1, 6, 0, '121212 1C1C1B 282826 3B3B38 EFEEEA A8A69F E4E1D8 1A1A18 9FB0B8 8CC495 E0BC6A F08C84'],
    ['d2', '모닥불', 'Campfire', 1, 12, 0, '1A120D 261A13 34241A 4B3526 F7E9DC C4A48C F08A3C 2A1200 E8C25A 9CC47A F0B84C FF8672'],
    ['d3', '한밤', 'Midnight', 1, 8, 0, '0D1420 141E2E 1D2A3E 2C3D57 E6EEF9 97A9C2 6FA8FF 06172E 9C93FF 64CBA0 E8BE62 FF8792'],
    ['d4', '또렷', 'Sharp', 1, 4, 0, '000000 000000 1C1C1C 9A9A9A FFFFFF DADADA FFE100 000000 5CE1FF 5CFF8A FFC04A FF8A8A'],
    ['d5', '누구나', 'For every eye', 1, 8, 0, '11161D 1A212A 25303C 384655 EDF2F7 A6B3C1 56B4E9 04202F F0A33C 3FC7A2 F0E442 FF9150'],
    ['d6', '달빛', 'Moonlight', 1, 16, 1, '1B1826 262235 332D46 494163 F0EAFB B6AACB D3B4FF 25123F A9D0FF 9BD8B8 F2CD94 FFA3B1'],
    ['d7', '네온', 'Neon', 1, 6, 1, '08080F 11111C 1B1B2B 31314C F0F0FF A2A2C6 00F0C8 00231C FF5CD6 5CFF7A FFE14A FF6B8A'],
    ['d8', '흑백 영화', 'Silver screen', 1, 0, 0, '151515 1F1F1F 2C2C2C 454545 E8E8E8 A3A3A3 C9C9C9 151515 8F8F8F A9C9A9 D8C89A E39A9A'],
    ['d9', '밤숲', 'Night forest', 1, 10, 0, '0E1610 16211A 213026 334639 E6F1E6 9DB5A0 7CCB84 0A2410 D6B46A 6FD3A0 E6BF5E F58F7C'],
    ['d10', '심해', 'Deep sea', 1, 10, 1, '07161B 0E2229 16313A 264954 E0F4F6 8FB4BC 35C9D8 00252B 6EA3FF 58D0A0 E9C265 FF8C86'],
    ['d11', '불꽃놀이', 'Fireworks', 1, 14, 1, '1A0F1C 26172A 35213A 4F3355 FBEAF6 C5A3BF FF8A5C 2E0E00 FF7EB6 9FD07C FFC857 FF8080'],
    ['d12', '밤벚꽃', 'Night sakura', 1, 16, 0, '1C1418 281D22 372830 523B46 FAECF0 C7A7B1 FF9DB8 3A0A1C A9CC8C 95CC8F ECC078 FF8E86']
  ].map(function (x) { return palette({ id: x[0], name: x[1], en: x[2], dark: !!x[3], radius: x[4], gradient: !!x[5], c: x[6].split(' ').map(unhex) }); });
  // 차례: window surface surface2 line ctl text sub accent onAccent accent2 marker good warn danger
  var CLAUDE = { light: 'F3EFE6 FBF8F1 EAE4D7 D5CCBA 877C69 26242C 625C58 A8492A FFFAF2 2A6468 F0D68A 3A6B3C 855600 A32B34', dark: '1D1B20 27242A 332F36 443F46 857C80 EEE6D8 B5AAA0 EB9670 2A1409 8AC2BC 5C4A1E 93C48C E3B45F F2938F' };
  var SIMPLE = { light: 'F5F6FA FFFFFF F0F1F6 E3E5EC 6A6F7E 15171C 6A6F7E 5B5BF0 FFFFFF 5B5BF0 EEEEFD 2EA043 9A6400 DC3545', dark: '111215 1B1C21 24262D 2E3038 9A9CAA ECECF1 9A9CAA 7C5CFF FFFFFF 7C5CFF 2A2C34 46D17E FFC14D FF5D6C' };
  var TOKENS = ['window', 'surface', 'surface2', 'line', 'ctl', 'text', 'sub', 'accent', 'on-accent', 'accent2', 'marker', 'good', 'warn', 'danger'];

  // ── 저장 · 적용 ──
  var IDS = ['auto', 'light', 'dark', 'light-plus', 'dark-plus', 'claude-light', 'claude-dark'], opt = { brand: null, lang: null, key: 'now' }, onChange = [], mq = root.matchMedia ? root.matchMedia('(prefers-color-scheme: dark)') : null;
  function canon(s) { return s === 'simple-light' ? 'light' : s === 'simple-dark' ? 'dark' : s; }
  function get(k, d) { try { var v = root.localStorage.getItem(opt.key + '.' + k); return v === null ? d : v; } catch (e) { return d; } }
  function set(k, v) { try { if (v === null) root.localStorage.removeItem(opt.key + '.' + k); else root.localStorage.setItem(opt.key + '.' + k, v); } catch (e) { } }
  function mine() { try { return JSON.parse(get('palettes', '[]')).map(fromObj).filter(function (p) { return p && p.id; }).slice(0, 50); } catch (e) { return []; } }
  function save(list) { set('palettes', '[' + list.map(function (p) { return '{"id":"' + p.id + '",' + toJson(p).slice(1); }).join(',') + ']'); }
  function find(id) { return PRESETS.concat(mine()).find(function (p) { return p.id === id; }); }
  function plus(dark) { var id = get('plus.' + (dark ? 'dark' : 'light')), p = id && find(id); return p && p.dark === dark ? p : find(dark ? 'd3' : 'l3'); }
  function current() { var t = canon(get('theme', 'auto')); if (IDS.indexOf(t) > 0) return t; var d = !!(mq && mq.matches), s = get('auto.' + (d ? 'dark' : 'light')), ok = d ? ['dark', 'dark-plus', 'claude-dark'] : ['light', 'light-plus', 'claude-light']; return ok.indexOf(s) >= 0 ? s : ok[0]; }
  /** 토큰 값 (CSS 변수 이름 → 색) */
  function tokens(id, pal) {
    var dark = /dark/.test(id), v;
    if (/plus/.test(id)) { var p = safe(pal || plus(dark)), c = p.c; v = [c[W], c[S], c[S2], c[LN], c[SB], c[TX], c[SB], c[AC], c[OA], c[A2], mix(c[S], c[AC], dark ? 0.30 : 0.16), c[GD], c[WN], c[DG]]; }
    else { v = (/claude/.test(id) ? CLAUDE : SIMPLE)[dark ? 'dark' : 'light'].split(' ').map(unhex); if (!/claude/.test(id) && opt.brand) { var b = unhex(opt.brand), bg = [v[0], v[1]]; v[7] = v[9] = push(b, 3, dark ? 1 : -1, bg); v[8] = contrast(0xFFFFFF, v[7]) >= 3.5 ? 0xFFFFFF : 0x101114; v[10] = mix(v[1], v[7], dark ? 0.28 : 0.12); } }
    var o = {}; TOKENS.forEach(function (n, i) { o['--' + n] = hex(v[i]); }); return o;
  }
  function paint(el, id, pal) {
    var t = tokens(id, pal), dark = /dark/.test(id), p = /plus/.test(id) ? pal || plus(dark) : null; for (var k in t) el.style.setProperty(k, t[k]);
    el.style.setProperty('--radius', p ? p.radius + 'px' : '10px'); el.style.setProperty('--dens', p ? [0.86, 1, 1.16][p.density] : 1); el.style.setProperty('--fs', p ? p.fontScale / 100 : 1); el.style.setProperty('--fill', p && p.gradient ? 'linear-gradient(100deg,var(--accent),var(--accent2))' : 'var(--accent)');
    el.dataset.look = /claude/.test(id) ? 'claude' : p ? 'plus' : 'simple'; el.dataset.dark = dark ? '1' : '0'; el.style.colorScheme = dark ? 'dark' : 'light';
  }
  function apply() { var id = current(), d = root.document; paint(d.documentElement, id); var m = d.querySelector('meta[name=theme-color]'); if (m) m.content = tokens(id)['--window']; onChange.forEach(function (f) { f(id); }); return id; }
  function init(o) { Object.assign(opt, o || {}); if (mq && !init.done) { init.done = 1; (mq.addEventListener ? mq.addEventListener.bind(mq, 'change') : mq.addListener.bind(mq))(function () { if (current() !== init.last) init.last = apply(); }); root.addEventListener('storage', function (e) { if (!e.key || e.key.indexOf(opt.key + '.') === 0) apply(); }); } return init.last = apply(); }
  function choose(id) { set('theme', canon(id)); return apply(); }
  // ── 고르기 화면: 테마 · 자동일 때 양쪽 · 팔레트 고르기 / 만들기 / 공유 ──
  var KO = { theme: '테마', auto: '자동 (기기 설정)', light: '심플 라이트', dark: '심플 다크', 'light-plus': '라이트 플러스', 'dark-plus': '다크 플러스', 'claude-light': '클로드 에디션 라이트', 'claude-dark': '클로드 에디션 다크', whenLight: '밝을 때', whenDark: '어두울 때', palette: '팔레트', edit: '색 바꾸기', close: '닫기', one: '한 가지 색으로', random: '무작위', undo: '되돌리기', fix: '읽히게 고치기', low: '잘 안 보이는 글자가 있습니다.', save: '저장', name: '이름', del: '지우기', code: '공유 코드', copy: '복사', add: '가져오기', bad: '팔레트 코드가 아니거나 중간이 잘렸습니다.', full: '팔레트는 50개까지 저장할 수 있습니다.', back: '심플 테마로 돌아가기', mine: '내 팔레트', corners: '모서리', grad: '두 색 섞기', roles: ['창 바탕', '칸 바탕', '칸 바탕 2', '선', '글자', '보조 글자', '포인트', '포인트 위 글자', '두 번째 포인트', '좋음', '주의', '위험'], sample: '제목', sampleSub: '이렇게 보입니다', ok: '확인', cancel: '취소' };
  var EN = { theme: 'Theme', auto: 'Auto (device setting)', light: 'Simple light', dark: 'Simple dark', 'light-plus': 'Light Plus', 'dark-plus': 'Dark Plus', 'claude-light': 'Claude Edition light', 'claude-dark': 'Claude Edition dark', whenLight: 'When light', whenDark: 'When dark', palette: 'Palette', edit: 'Edit colours', close: 'Close', one: 'From one colour', random: 'Random', undo: 'Undo', fix: 'Make readable', low: 'Some text is hard to read.', save: 'Save', name: 'Name', del: 'Delete', code: 'Share code', copy: 'Copy', add: 'Import', bad: 'This is not a palette code, or part of it is missing.', full: 'You can keep up to 50 palettes.', back: 'Back to the simple theme', mine: 'My palette', corners: 'Corners', grad: 'Blend two colours', roles: ['Window', 'Surface', 'Surface 2', 'Line', 'Text', 'Secondary text', 'Accent', 'Text on accent', 'Second accent', 'Good', 'Warning', 'Danger'], sample: 'Heading', sampleSub: 'It will look like this', ok: 'OK', cancel: 'Cancel' };
  function el(tag, attrs, kids) { var e = root.document.createElement(tag); for (var k in attrs || {}) { var v = attrs[k]; if (v === null || v === undefined || v === false) continue; if (k === 'text') e.textContent = v; else if (k.slice(0, 2) === 'on') e.addEventListener(k.slice(2), v); else e.setAttribute(k, v === true ? '' : v); } (kids || []).forEach(function (c) { if (c) e.appendChild(c); }); return e; }
  function art(p) {
    var h = p.c.map(hex), ns = 'http://www.w3.org/2000/svg', s = root.document.createElementNS(ns, 'svg'); s.setAttribute('viewBox', '0 0 70 40'); s.setAttribute('aria-hidden', 'true');
    function r(x, y, w, hh, f, rx) { var q = root.document.createElementNS(ns, 'rect'); [['x', x], ['y', y], ['width', w], ['height', hh], ['fill', f], ['rx', rx || 0]].forEach(function (a) { q.setAttribute(a[0], a[1]); }); s.appendChild(q); return q; }
    var k = Math.min(10, p.radius) * 0.6; r(0, 0, 70, 40, h[W]); var c = r(5, 5, 60, 30, h[S], k); c.setAttribute('stroke', h[LN]); r(10, 11, 24, 3.2, h[TX]); r(10, 17, 17, 2.4, h[SB]); r(42, 11, 18, 10, h[AC], k * 0.7); if (p.gradient) r(53, 11, 7, 10, h[A2], k * 0.7); r(47, 15, 8, 2, h[OA]); [A2, GD, WN, DG].forEach(function (q, i) { r(10 + i * 8, 26, 5, 5, h[q], 2.5); }); return s;
  }
  function picker(host, o) {
    var t = Object.assign({}, (o && o.lang || opt.lang || root.document.documentElement.lang || root.navigator.language || 'ko').slice(0, 2) === 'ko' ? KO : EN, o && o.text), en = t.theme === 'Theme';
    function select(label, ids, now, fn) { var s = el('select', { 'class': 'nt-select', 'aria-label': label, onchange: function () { fn(s.value); draw(); } }, ids.map(function (i) { return el('option', { value: i, text: t[i], selected: i === now }); })); return el('div', { 'class': 'nt-row' }, [el('span', { text: label }), s]); }
    function gallery(dark) {
      var now = plus(dark), box = el('div', {}), tiles = el('div', { 'class': 'nt-tiles' }, mine().filter(function (p) { return p.dark === dark; }).concat(PRESETS.filter(function (p) { return p.dark === dark; })).map(function (p) { return el('button', { type: 'button', 'class': 'nt-tile', 'aria-pressed': String(p.id === now.id), onclick: function () { set('plus.' + (dark ? 'dark' : 'light'), p.id); apply(); draw(); } }, [art(p), el('span', { text: en && p.en ? p.en : p.name })]); }));
      box.appendChild(tiles); box.appendChild(el('div', { 'class': 'nt-tools' }, [el('button', { type: 'button', 'class': 'nt-btn', text: t.edit, onclick: function () { maker(now, dark); } }), el('button', { type: 'button', 'class': 'nt-btn', text: t.add, onclick: importer }), el('button', { type: 'button', 'class': 'nt-btn', text: t.code, onclick: function () { share(now); } })])); return box;
    }
    function dialog(title, body, acts) { var d = el('dialog', { 'class': 'nt-dialog', onclose: function () { d.remove(); } }, [el('h2', { text: title }), body, el('div', { 'class': 'nt-acts' }, acts(function () { d.close(); }))]); root.document.body.appendChild(d); d.showModal(); return d; }
    function store(p) { var l = mine(), i = l.findIndex(function (x) { return x.id === p.id; }); if (i >= 0) l[i] = p; else if (l.length >= 50) { root.alert(t.full); return false; } else { p.id = Array.from(root.crypto.getRandomValues(new Uint8Array(4))).map(function (x) { return x.toString(16).padStart(2, '0'); }).join(''); l.push(p); } p.en = null; p.name = cleanName(p.name) || t.mine; save(l); set('plus.' + (p.dark ? 'dark' : 'light'), p.id); if (!/plus/.test(current())) choose(p.dark ? 'dark-plus' : 'light-plus'); apply(); draw(); return true; }
    function share(p) { var a = el('textarea', { 'class': 'nt-area', readonly: true, rows: 5 }), q = copy(p); if (en && p.en) q.name = p.en; a.value = toCode(q); dialog(t.code, a, function (close) { return [el('button', { type: 'button', 'class': 'nt-btn quiet', text: t.close, onclick: close }), el('button', { type: 'button', 'class': 'nt-btn primary', text: t.copy, onclick: function () { a.select(); (root.navigator.clipboard ? root.navigator.clipboard.writeText(a.value) : Promise.reject()).catch(function () { root.document.execCommand('copy'); }).then(close); } })]; }); }
    function importer() { var a = el('textarea', { 'class': 'nt-area', rows: 5, placeholder: 'NOWP1.…' }), m = el('p', { 'class': 'nt-danger', role: 'alert' }); dialog(t.add, el('div', {}, [a, m]), function (close) { return [el('button', { type: 'button', 'class': 'nt-btn quiet', text: t.cancel, onclick: close }), el('button', { type: 'button', 'class': 'nt-btn primary', text: t.add, onclick: function () { var p = fromCode(a.value); if (!p) { m.textContent = t.bad; return; } p.id = ''; if (store(p)) close(); } })]; }); }
    function maker(start, dark) {
      var p = copy(start), undo = [], own = !start.en && !!start.id; if (!own) p.id = ''; var pre = el('div', { 'class': 'nt-pre' }, [el('strong', { text: t.sample }), el('p', { 'class': 'nt-sub', text: t.sampleSub }), el('div', { 'class': 'nt-tools' }, [el('span', { 'class': 'nt-btn primary', text: t.ok }), el('span', { 'class': 'nt-btn', text: t.cancel }), el('span', { 'class': 'nt-good', text: t.roles[9] }), el('span', { 'class': 'nt-warn', text: t.roles[10] }), el('span', { 'class': 'nt-danger', text: t.roles[11] })])]);
      var ins = t.roles.map(function (r, i) { return el('input', { type: 'color', 'aria-label': r, oninput: function (e) { step(function () { p.c[i] = unhex(e.target.value); }, true); } }); }), labs = t.roles.map(function (r, i) { return el('label', {}, [ins[i], el('span', { text: r })]); });
      var name = el('input', { 'class': 'nt-input', maxlength: 40, value: own ? start.name : '', placeholder: t.mine, 'aria-label': t.name }), rad = el('input', { type: 'range', min: 0, max: 20, 'aria-label': t.corners, oninput: function () { step(function () { p.radius = +rad.value; }, true); } }), gr = el('input', { type: 'checkbox', 'class': 'nt-switch', 'aria-label': t.grad, onchange: function () { step(function () { p.gradient = gr.checked; }); } }), warn = el('div', { 'class': 'nt-row' }, [el('span', { 'class': 'nt-warn', text: t.low }), el('button', { type: 'button', 'class': 'nt-btn', text: t.fix, onclick: function () { step(function () { p = Object.assign(fixed(p), { id: p.id }); }); } })]), last = 0;
      function step(f, soft) { var now = Date.now(); if (!(soft && now - last < 600)) undo.push(copy(p)); last = soft ? now : 0; f(); show(); }
      function swap(q) { step(function () { q.id = p.id; q.density = p.density; q.fontScale = p.fontScale; p = q; }); }
      function show() { p.c.forEach(function (c, i) { ins[i].value = hex(c).toLowerCase(); }); rad.value = p.radius; gr.checked = p.gradient; var bad = issues(p); warn.style.display = bad.length ? '' : 'none'; labs.forEach(function (l, i) { l.lastChild.className = bad.some(function (b) { return b.fore === i; }) ? 'bad' : ''; }); paint(pre, dark ? 'dark-plus' : 'light-plus', p); }
      var one = el('input', { type: 'color', style: 'position:absolute;opacity:0;pointer-events:none', tabindex: -1, 'aria-hidden': true, onchange: function () { swap(fromColor(unhex(one.value), dark)); } });
      var body = el('div', {}, [pre, warn, el('div', { 'class': 'nt-tools' }, [el('button', { type: 'button', 'class': 'nt-btn', text: t.one, onclick: function () { one.value = hex(p.c[AC]).toLowerCase(); one.click(); } }), one, el('button', { type: 'button', 'class': 'nt-btn', text: t.random, onclick: function () { swap(random(Math.floor(Math.random() * 2147483647), dark)); } }), el('button', { type: 'button', 'class': 'nt-btn', text: t.undo, onclick: function () { if (undo.length) { p = undo.pop(); show(); } } })]), el('div', { 'class': 'nt-roles' }, labs), el('div', { 'class': 'nt-row' }, [el('span', { text: t.corners }), rad]), el('div', { 'class': 'nt-row' }, [el('span', { text: t.grad }), gr]), el('div', { 'class': 'nt-row' }, [el('span', { text: t.name }), name])]); show();
      dialog(t.palette, body, function (close) { return [own ? el('button', { type: 'button', 'class': 'nt-btn quiet danger', text: t.del, onclick: function () { save(mine().filter(function (x) { return x.id !== p.id; })); apply(); draw(); close(); } }) : null, el('button', { type: 'button', 'class': 'nt-btn quiet', text: t.cancel, onclick: close }), el('button', { type: 'button', 'class': 'nt-btn primary', text: t.save, onclick: function () { p.name = name.value; if (store(p)) close(); } })].filter(Boolean); });
    }
    function draw() {
      host.textContent = ''; var now = canon(get('theme', 'auto')), sideL = get('auto.light', 'light'), sideD = get('auto.dark', 'dark'); host.appendChild(select(t.theme, IDS, now, choose));
      if (now === 'auto') { host.appendChild(select(t.whenLight, ['light', 'light-plus', 'claude-light'], sideL, function (v) { set('auto.light', v); apply(); })); if (sideL === 'light-plus') host.appendChild(gallery(false)); host.appendChild(select(t.whenDark, ['dark', 'dark-plus', 'claude-dark'], sideD, function (v) { set('auto.dark', v); apply(); })); if (sideD === 'dark-plus') host.appendChild(gallery(true)); }
      else if (/plus/.test(now)) host.appendChild(gallery(now === 'dark-plus'));
      if (/plus|claude/.test(current())) host.appendChild(el('button', { type: 'button', 'class': 'nt-btn nt-safe', text: t.back, onclick: function () { set('auto.light', null); set('auto.dark', null); choose('auto'); draw(); } }));
    }
    draw(); return { redraw: draw };
  }
  return { ROLES: ROLES, IDS: IDS, PRESETS: PRESETS, CLAUDE: CLAUDE, hex: hex, unhex: unhex, toLch: toLch, fromLch: fromLch, contrast: contrast, issues: issues, fixed: fixed, fromColor: fromColor, random: random, dominant: dominant, toCode: toCode, fromCode: fromCode, sameLook: sameLook, palette: palette, init: init, apply: apply, choose: choose, current: current, tokens: tokens, picker: typeof picker === 'undefined' ? null : picker, onChange: function (f) { onChange.push(f); } };
});
