/* PlayNow Host UI - dependency-free single page app.
 * Pages map to the server routes: / (overview), /pin (pair & devices), /apps, /config (streaming settings),
 * /troubleshooting (status & logs), /password (account), /login, /welcome.
 * GPL-3.0. Part of PlayNow Host, a fork of Apollo / Sunshine. */
(function () {
  'use strict';
  var S = window.PNH_STRINGS || {};
  var store = { get: function (k, d) { try { var v = localStorage.getItem(k); return v == null ? d : v; } catch (e) { return d; } },
                set: function (k, v) { try { localStorage.setItem(k, v); } catch (e) {} } };
  var lang = store.get('pnh.lang', (navigator.language || 'en').toLowerCase().indexOf('ko') === 0 ? 'ko' : 'en');
  document.documentElement.lang = lang;

  /* The host tells which system it runs on; remembered so the next page is right from the start. */
  var X = window.PNH_LINUX, linux = store.get('pnh.platform', '') === 'linux';
  function setPlatform(p) {
    if (!p || (p === 'linux') === linux) return false;
    linux = p === 'linux'; store.set('pnh.platform', p); applyPlatform(); render();
    return true;
  }
  var explainAll = window.PNH_EXPLAIN;
  function applyPlatform() {
    window.PNH_EXPLAIN = !linux ? explainAll : X.explain.concat(explainAll.filter(function (e) {
      return X.hideExplain.indexOf(e.id) < 0 && !X.explain.some(function (x) { return x.id === e.id; });
    }));
  }
  applyPlatform();

  function t(key) {
    var v = (linux && X.strings[key]) || S[key], s = v ? (lang === 'ko' ? v[1] : v[0]) : key;
    for (var i = 1; i < arguments.length; i++) s = s.split('{' + (i - 1) + '}').join(arguments[i]);
    return s;
  }

  /* ── tiny DOM builder ── */
  function h(tag, attrs) {
    var el = document.createElement(tag);
    if (attrs) for (var k in attrs) {
      var v = attrs[k];
      if (v == null || v === false) continue;
      if (k === 'class') el.className = v;
      else if (k === 'text') el.textContent = v;
      else if (k === 'html') el.innerHTML = v;
      else if (k.indexOf('on') === 0) el.addEventListener(k.slice(2), v);
      else if (k === 'value') el.value = v;
      else if (k === 'checked') el.checked = !!v;
      else el.setAttribute(k, v === true ? '' : v);
    }
    for (var j = 2; j < arguments.length; j++) add(el, arguments[j]);
    if (tag === 'select') el.classList.add('nt-select');
    else if (tag === 'textarea') el.classList.add('nt-area');
    else if (tag === 'input' && /^(text|password|number)$/.test(el.type)) el.classList.add('nt-input');
    else if (tag === 'section') section(el);
    return el;
  }
  /* A section is a heading, an optional explanation and a body; the theme decides how they stand together. */
  function section(el) {
    if (el.classList.contains('hero')) return;
    el.classList.add('nt-sec');
    var body = h('div', { class: 'nt-body' }), at = el.firstElementChild;
    if (at && at.tagName === 'H2') at = at.nextElementSibling;
    if (at && at.tagName === 'P') { at.className = 'nt-sub'; at = at.nextElementSibling; }
    while (at) { var next = at.nextElementSibling; body.appendChild(at); at = next; }
    if (body.firstChild) el.appendChild(body);
  }
  function add(el, c) {
    if (c == null || c === false) return;
    if (Array.isArray(c)) c.forEach(function (x) { add(el, x); });
    else el.appendChild(c.nodeType ? c : document.createTextNode(String(c)));
  }
  function clear(el) { while (el.firstChild) el.removeChild(el.firstChild); return el; }

  function toast(msg, bad) {
    var el = h('div', { class: 'toast' + (bad ? ' bad' : ''), role: 'status', text: msg });
    document.body.appendChild(el);
    setTimeout(function () { el.remove(); }, 4200);
  }

  /* ── API ── */
  function api(path, body) {
    var opt = { credentials: 'same-origin', headers: {} };
    if (body !== undefined) { opt.method = 'POST'; opt.headers['Content-Type'] = 'application/json'; opt.body = JSON.stringify(body); }
    return fetch(path, opt).then(function (r) {
      if (r.status === 401) { location.href = '/login?redir=.' + location.pathname; throw new Error('unauthorized'); }
      var ct = r.headers.get('content-type') || '';
      var p = ct.indexOf('json') >= 0 ? r.json() : r.text();
      return p.then(function (data) {
        if (!r.ok) throw new Error((data && data.error) || ('HTTP ' + r.status));
        return data;
      });
    });
  }
  function fail(e) { if (e && e.message !== 'unauthorized') toast(t('err_generic', e.message || e), true); }

  /* ── icons (inline, original line icons) ── */
  var ICON = {
    overview: 'M4 13h6V4H4zm10 7h6v-9h-6zM4 20h6v-5H4zm10-11h6V4h-6z',
    pair: 'M7 7h10v10H7zM3 12h4M17 12h4M12 3v4M12 17v4',
    apps: 'M5 4h5v5H5zM14 4h5v5h-5zM5 15h5v5H5zM14 15h5v5h-5z',
    settings: 'M4 7h10M18 7h2M4 17h4M12 17h8M16 5v4M10 15v4',
    troubleshoot: 'M4 19h16M6 16l4-6 3 3 5-7',
    look: 'M12 3a9 9 0 100 18c1.4 0 2-1 1.6-2.2-.5-1.6.5-2.8 2.1-2.8H18a3 3 0 003-3c0-5.5-4-10-9-10zM7.5 12.5v.01M9.5 8v.01M14.5 8v.01',
    account: 'M12 12a4 4 0 100-8 4 4 0 000 8zM4 20c1.5-4 4.5-6 8-6s6.5 2 8 6',
  };
  function icon(name) {
    var svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
    svg.setAttribute('viewBox', '0 0 24 24'); svg.setAttribute('fill', 'none'); svg.setAttribute('stroke', 'currentColor');
    svg.setAttribute('stroke-width', '1.8'); svg.setAttribute('stroke-linecap', 'round'); svg.setAttribute('stroke-linejoin', 'round');
    svg.setAttribute('aria-hidden', 'true');
    var p = document.createElementNS('http://www.w3.org/2000/svg', 'path'); p.setAttribute('d', ICON[name]); svg.appendChild(p);
    return svg;
  }

  /* ── controls ── */
  function seg(options, value, onpick, label) {
    return h('div', { class: 'nt-seg', role: 'group', 'aria-label': label }, options.map(function (o) {
      return h('button', { type: 'button', 'aria-pressed': String(o[0] === value), onclick: function () { onpick(o[0]); }, text: o[1] });
    }));
  }
  function sw(checked, onchange, label) {
    var input = h('input', { type: 'checkbox', role: 'switch', class: 'nt-switch', checked: checked, 'aria-label': label || '', onchange: function () { onchange(input.checked); } });
    return input;
  }
  function modal(title, body, actions) {
    var bg = h('div', { class: 'modal-bg', onclick: function (e) { if (e.target === bg) close(); } });
    function close() { bg.remove(); document.removeEventListener('keydown', esc); }
    function esc(e) { if (e.key === 'Escape') close(); }
    document.addEventListener('keydown', esc);
    var box = h('div', { class: 'modal', role: 'dialog', 'aria-modal': 'true', 'aria-label': title }, h('h2', { text: title }), body,
      h('div', { class: 'row end', style: 'margin-top:16px' }, actions(close)));
    bg.appendChild(box); document.body.appendChild(bg);
    var f = box.querySelector('input,select,textarea,button'); if (f) f.focus();
    return close;
  }

  /* ── shell ── */
  var route = (location.pathname.replace(/\/+$/, '') || '/');
  var app = document.getElementById('app');
  var pollTimer = null;

  function themeSelect() {
    var now = store.get('pnh.theme', 'auto');
    var sel = h('select', { 'aria-label': t('theme'), onchange: function () { NowTheme.choose(sel.value); } }, NowTheme.IDS.map(function (id) { return h('option', { value: id, text: t('th_' + id) }); }));
    sel.value = NowTheme.IDS.indexOf(now) < 0 ? 'auto' : now;
    return sel;
  }
  function langSeg() { return seg([['ko', '한국어'], ['en', 'English']], lang, setLang, t('language')); }
  function setLang(v) { store.set('pnh.lang', v); lang = v; document.documentElement.lang = v; NowTheme.init({ lang: v }); render(); }

  function shell(title, sub, content, dock) {
    var nav = [['/', 'overview'], ['/pin', 'pair'], ['/apps', 'apps'], ['/config', 'settings'], ['/troubleshooting', 'troubleshoot'], ['/password', 'account']];
    return h('div', { class: 'nt-app' },
      h('nav', { class: 'nt-nav', 'aria-label': t('menu') },
        h('div', { class: 'brand' }, h('img', { src: '/assets/icon-192.png', alt: '' }), h('div', null, 'PlayNow Host', h('small', { text: t('host_sub') }))),
        nav.map(function (n) {
          return h('a', { href: n[0], 'aria-current': route === n[0] ? 'page' : null }, icon(n[1]), h('span', { text: t(n[1]) }));
        }),
        h('a', { class: 'foot', href: '/config#look' }, icon('look'), h('span', { text: t('t_look') }))),
      h('main', { class: 'nt-page' },
        h('header', { class: 'nt-head' }, h('h1', { text: title }), sub ? h('p', { text: sub }) : null),
        content),
      dock);
  }

  /* ── Overview ── */
  function fmtSince(iso) {
    if (!iso) return '';
    var d = new Date(iso.replace(/([+-]\d\d)(\d\d)$/, '$1:$2'));
    if (isNaN(d)) return iso;
    var s = Math.max(0, Math.round((Date.now() - d) / 1000));
    var hh = Math.floor(s / 3600), mm = Math.floor(s % 3600 / 60), ss = s % 60;
    return (hh ? hh + ':' : '') + (hh ? String(mm).padStart(2, '0') : mm) + ':' + String(ss).padStart(2, '0');
  }

  function pageOverview() {
    var root = h('div', { class: 'grid' });
    var issuesBox = h('div', { class: 'list' }, h('div', { class: 'muted', text: '…' }));
    var shown = '';
    function draw(st) {
      if (setPlatform(st.platform)) return;
      // nothing new: leave the page alone (a selection or an open part stays). The clock runs while streaming.
      var now = JSON.stringify(st);
      if (now === shown && (st.stream || {}).state !== 'streaming') return;
      shown = now;
      clear(root);
      if (linux) st.service_state = { restarts: (st.service || {}).restarts, last_exit_code: (st.service || {}).exit };
      var stream = st.stream || {}, svc = st.service || {}, ss = st.service_state || {};
      var state = stream.state || 'idle';
      var live = state === 'streaming' || state === 'connected';
      var c = stream.client || {};
      var hero = h('section', { class: 'hero wide' + (live ? ' live' : '') },
        h('div', { class: 'big' }, h('span', { class: 'pulse', 'aria-hidden': 'true' }), t(state === 'streaming' ? 'streaming' : state === 'connected' ? 'connected' : state === 'stopped' ? 'stopped' : 'idle')),
        state === 'streaming'
          ? h('div', { class: 'sub' }, (c.name || '') + ' · ' + (stream.app || '') + ' · ' + c.width + '×' + c.height + ' @ ' + c.fps + (c.hdr ? ' HDR' : '') + ' · ' + fmtSince(stream.since))
          : h('div', { class: 'sub', text: t('idle_sub') }));
      root.appendChild(hero);

      // health
      var startOk = svc.start === 'auto' || svc.start === 'delayed-auto';
      var health = h('section', null, h('h2', { text: t('health') }),
        svc.start === 'missing' ? h('div', { class: 'issue bad' }, h('div', { class: 'fix', text: t('service_missing') })) : null,
        h('dl', { class: 'kv' },
          h('dt', { text: t('boot_start') }), h('dd', null, h('span', { class: 'pill ' + (startOk ? 'ok' : 'warn'), text: startOk ? t('yes') : t('no') })),
          h('dt', { text: t('recovery') }), h('dd', null, h('span', { class: 'pill ' + (svc.recovery ? 'ok' : 'warn'), text: svc.recovery ? t('yes') : t('no') })),
          h('dt', { text: t('restarts') }), h('dd', { text: String(ss.restarts || 0) }),
          ss.restarts ? [h('dt', { text: t('last_exit') }), h('dd', { class: 'mono', text: linux ? String(ss.last_exit_code) : '0x' + (ss.last_exit_code >>> 0).toString(16).toUpperCase() + ' · ' + (ss.last_exit || '') })] : null),
        (!startOk || !svc.recovery) && (linux || svc.start !== 'missing')
          ? h('div', { class: 'row', style: 'margin-top:12px' }, h('button', { class: 'nt-btn btn primary sm', onclick: function () {
              api('/api/playnow/service', { start: 'auto' }).then(function () { toast(t('done')); refresh(); }).catch(fail);
            }, text: t('fix_autostart') })) : null,
        (st.conflicts || []).length ? h('div', { class: 'issue bad', style: 'margin-top:12px' }, h('div', { class: 't', text: t('conflicts') }),
          h('div', { class: 'fix', text: t('conflicts_fix', st.conflicts.join(', ')) })) : null);
      root.appendChild(health);

      if (linux) {
        root.appendChild(cardComputer(st.linux || {}));
        root.appendChild(cardP2p(st.p2p || {}, refresh));
      }

      // PlayNow link
      if (!linux) root.appendChild(h('section', null, h('h2', { text: t('playnow_link') }),
        st.playnow_exe
          ? h('div', null, h('span', { class: 'pill ok', text: t('playnow_found') }), h('div', { class: 'mono muted', style: 'margin-top:6px', text: st.playnow_exe }))
          : h('div', { class: 'muted', text: t('playnow_missing') }),
        h('dl', { class: 'kv', style: 'margin-top:10px' },
          h('dt', { text: t('home_on_connect') }), h('dd', { text: { always: t('yes'), desktop: 'Desktop · PlayNow', never: t('no') }[st.home_mode] || st.home_mode }),
          h('dt', { text: t('match_res') }), h('dd', { text: st.match_resolution ? t('yes') : t('no') })),
        h('div', { class: 'row', style: 'margin-top:10px' }, h('a', { class: 'nt-btn btn sm', href: '/config#playnow', text: t('settings') }))));

      // host info
      root.appendChild(h('section', null, h('h2', { text: 'PlayNow Host' }),
        h('dl', { class: 'kv' },
          h('dt', { text: t('host_name') }), h('dd', { text: st.name || '' }),
          h('dt', { text: t('version') }), h('dd', { text: st.version || '' }),
          h('dt', { text: t('web_port') }), h('dd', { text: String(st.web_port || '') }),
          linux ? [h('dt', { text: t('package') }), h('dd', { text: { appimage: 'AppImage', deb: '.deb', rpm: '.rpm' }[(st.linux || {}).package] || t('pkg_folder') })] : null),
        linux ? updateRow(st, refresh) : null));

      // actions
      root.appendChild(h('section', null, h('h2', { text: t('quick') }),
        h('div', { class: 'row' },
          h('a', { class: 'nt-btn btn primary', href: '/pin', text: t('open_pairing') }),
          state === 'streaming' ? h('button', { class: 'nt-btn btn', onclick: function () { api('/api/apps/close', {}).then(refresh).catch(fail); }, text: t('close_app') }) : null,
          live ? h('button', { class: 'nt-btn btn', onclick: disconnectAll, text: t('disconnect_all') }) : null,
          h('button', { class: 'nt-btn btn', onclick: restartHost, text: t('restart_host') }))));

      root.appendChild(h('section', { class: 'wide' }, h('h2', { text: t('issues') }), issuesBox));
    }
    function refresh() { return api('/api/playnow/status').then(draw).catch(function (e) { if (e.message !== 'unauthorized') { clear(root).appendChild(h('div', { class: 'issue', text: t('offline') })); } }); }
    refresh();
    loadIssues(issuesBox, 4);
    pollTimer = setInterval(refresh, 3000);
    return shell(t('overview'), null, root);
  }

  /* ── Linux: what this computer can do ── */
  function cmd(text) { return h('code', { class: 'cmd', text: text }); }
  function cardComputer(l) {
    var cap = l.capture || '', enc = l.encoder || '';
    return h('section', null, h('h2', { text: t('pc_title') }),
      h('dl', { class: 'kv pills' },
        h('dt', { text: t('capture') }), h('dd', null, h('span', { class: 'pill ' + (cap ? 'ok' : 'warn'), text: t('cap_' + (cap || 'none')) })),
        h('dt', { text: t('encoder') }), h('dd', null, h('span', { class: 'pill ' + (enc ? 'ok' : 'warn'), text: enc === 'software' ? t('enc_software') : enc ? { vaapi: 'VAAPI', nvenc: 'NVENC' }[enc] || enc : t('enc_none') })),
        h('dt', { text: t('input_dev') }), h('dd', null, h('span', { class: 'pill ' + (l.uinput ? 'ok' : 'warn'), text: l.uinput ? t('yes') : t('no') }))),
      !l.uinput ? h('div', { class: 'issue' }, h('div', { class: 'fix', text: t('input_help') }), cmd(l.package === 'appimage' ? './PlayNowHost-*.AppImage setup' : 'playnowhost setup')) : null,
      !cap ? h('div', { class: 'issue' }, h('div', { class: 'fix', text: t('cap_none_help') })) : null,
      cap === 'portal' ? h('p', { class: 'muted small', text: t('cap_portal_help') }) : null,
      cap && enc === 'software' ? h('p', { class: 'muted small', text: t('enc_sw_help') }) : null);
  }

  /* ── Linux: connection code (on Windows this is part of PlayNow for Windows) ── */
  function cardP2p(p, refresh) {
    function send(body) { api('/api/playnow/p2p', body).then(refresh).catch(fail); }
    var devices = p.devices || [], connected = devices.filter(function (d) { return d.kind !== 'searching'; }).length;
    return h('section', null, h('h2', { text: t('p2p_title') }), h('p', { class: 'muted small', text: t('p2p_help') }),
      p.on ? [
        h('div', { class: 'code', text: p.code }),
        h('div', { class: 'small ' + (p.state === 'no-relay' ? 'bad' : 'muted'), text: t('p2p_' + (p.state === 'off' ? 'starting' : p.state), connected) }),
        p.nat === 'symmetric' ? h('p', { class: 'muted small', text: t('p2p_sym') }) : null,
        devices.map(function (d) { return h('div', { class: 'small', text: d.name + ' · ' + t('kind_' + d.kind) + (d.ms >= 0 ? ' · ' + d.ms + ' ms' : '') }); }),
        h('div', { class: 'row', style: 'margin-top:12px' },
          h('button', { class: 'nt-btn btn primary sm', onclick: function () { navigator.clipboard.writeText(p.code).then(function () { toast(t('p2p_copied')); }, fail); }, text: t('p2p_copy') }),
          h('button', { class: 'nt-btn btn sm', onclick: function () { if (confirm(t('p2p_new_ask'))) send({ renew: true }); }, text: t('p2p_new') }),
          h('button', { class: 'nt-btn btn sm', onclick: function () { send({ on: false }); }, text: t('p2p_off') })),
      ] : h('button', { class: 'nt-btn btn', onclick: function () {
        modal(t('p2p_title'), h('p', { text: t('p2p_warn') }), function (close) {
          return [h('button', { class: 'nt-btn btn quiet', onclick: close, text: t('cancel') }),
            h('button', { class: 'nt-btn btn primary', onclick: function () { close(); send({ on: true }); }, text: t('p2p_on') })];
        });
      }, text: t('p2p_on') }));
  }

  /* ── Linux: update from here ── */
  function updateRow(st, refresh) {
    var u = st.update || {}, busy = u.state === 'checking' || u.state === 'downloading' || u.state === 'installing', admin = /^(deb|rpm)$/.test((st.linux || {}).package);
    function go(action) { api('/api/playnow/host-update', { action: action }).then(refresh).catch(fail); }
    return h('div', { style: 'margin-top:12px' },
      u.state === 'failed' ? h('div', { class: 'issue bad' }, h('div', { class: 'fix', text: t('upd_failed', u.message) }))
        : busy ? h('p', { class: 'muted small', text: t('upd_busy') + (u.state === 'downloading' ? ' ' + u.progress + '%' : '') })
        : u.available ? h('p', { class: 'small', text: t('upd_ready', u.latest) })
        : u.latest ? h('p', { class: 'muted small', text: t('upd_newest') }) : null,
      u.available && admin && !busy ? h('p', { class: 'muted small', text: t('upd_admin') }) : null,
      busy ? null : h('div', { class: 'row' }, u.available
        ? h('button', { class: 'nt-btn btn primary sm', onclick: function () { go('install'); }, text: t('upd_install', u.latest) })
        : h('button', { class: 'nt-btn btn sm', onclick: function () { go('check'); }, text: t('upd_check') })));
  }

  function loadIssues(box, max) {
    api('/api/logs').then(function (text) {
      clear(box);
      var found = window.pnhExplainLog(text).slice(0, max || 20);
      if (!found.length) { box.appendChild(h('div', { class: 'muted', text: t('no_issues') })); return; }
      found.forEach(function (f) {
        var r = f.rule;
        box.appendChild(h('div', { class: 'issue' + (r.sev === 'bad' ? ' bad' : '') },
          h('div', { class: 't' }, (lang === 'ko' ? r.title[1] : r.title[0]) + (f.count > 1 ? '  ×' + f.count : '')),
          h('div', { class: 'fix', text: lang === 'ko' ? r.fix[1] : r.fix[0] }),
          h('details', null, h('summary', { class: 'small muted', text: t('see_log') }), h('pre', { class: 'mono', text: f.lines.join('\n') }))));
      });
    }).catch(function () { clear(box); });
  }

  function restartHost() {
    api('/api/restart', {}).catch(function () {});
    toast(t('restarting'));
    setTimeout(function () { location.reload(); }, 6000);
  }
  function disconnectAll() {
    api('/api/clients/list').then(function (r) {
      return Promise.all((r.named_certs || []).filter(function (c) { return c.connected; }).map(function (c) { return api('/api/clients/disconnect', { uuid: c.uuid }); }));
    }).then(function () { toast(t('done')); }).catch(fail);
  }

  /* ── Pair & devices ── */
  var PERMS = [
    ['input_controller', 0x100, 'Controller', '컨트롤러'], ['input_touch', 0x200, 'Touch', '터치'], ['input_pen', 0x400, 'Pen', '펜'],
    ['input_mouse', 0x800, 'Mouse', '마우스'], ['input_kbd', 0x1000, 'Keyboard', '키보드'],
    ['clipboard_set', 0x10000, 'Send clipboard', '클립보드 보내기'], ['clipboard_read', 0x20000, 'Read clipboard', '클립보드 읽기'],
    ['file_upload', 0x40000, 'Upload files', '파일 올리기'], ['file_download', 0x80000, 'Download files', '파일 내려받기'],
    ['server_cmd', 0x100000, 'Server commands', '서버 명령'],
    ['list', 0x1000000, 'List apps', '앱 목록'], ['view', 0x2000000, 'View stream', '화면 보기'], ['launch', 0x4000000, 'Launch apps', '앱 실행'],
  ];

  function pagePair() {
    var wrap = h('div', { class: 'grid' });
    // PIN
    var digits = [0, 1, 2, 3].map(function (i) {
      return h('input', { type: 'text', inputmode: 'numeric', maxlength: '1', 'aria-label': 'PIN ' + (i + 1), oninput: function (e) {
        e.target.value = e.target.value.replace(/\D/g, '');
        if (e.target.value && digits[i + 1]) digits[i + 1].focus();
      }, onkeydown: function (e) { if (e.key === 'Backspace' && !e.target.value && digits[i - 1]) digits[i - 1].focus(); } });
    });
    var nameIn = h('input', { type: 'text', placeholder: 'Galaxy, Retroid…', 'aria-label': t('device_name') });
    wrap.appendChild(h('section', null, h('h2', { text: t('pin_title') }), h('p', { class: 'muted', text: t('pin_help') }),
      h('div', { class: 'pin' }, digits),
      h('div', { style: 'margin-top:12px' }, h('label', { class: 'small muted', text: t('device_name') }), nameIn),
      h('div', { class: 'row', style: 'margin-top:12px' }, h('button', { class: 'nt-btn btn primary', onclick: function () {
        var pin = digits.map(function (d) { return d.value; }).join('');
        if (pin.length !== 4) { digits[0].focus(); return; }
        api('/api/pin', { pin: pin, name: nameIn.value || 'PlayNow device' }).then(function (r) {
          if (r.status === true || r.status === 'true') { toast(t('paired_ok')); digits.forEach(function (d) { d.value = ''; }); loadDevices(); }
          else toast(t('pair_fail'), true);
        }).catch(function () { toast(t('pair_fail'), true); });
      }, text: t('pair_btn') }))));
    // OTP
    var pass = h('input', { type: 'text', 'aria-label': t('passphrase'), placeholder: t('passphrase') });
    var otpOut = h('div', { class: 'otp' });
    wrap.appendChild(h('section', null, h('h2', { text: t('otp_title') }), h('p', { class: 'muted', text: t('otp_help') }), pass,
      h('div', { class: 'row', style: 'margin-top:10px' }, h('button', { class: 'nt-btn btn', onclick: function () {
        if (pass.value.length < 4) { pass.focus(); return; }
        api('/api/otp', { passphrase: pass.value, deviceName: nameIn.value || '' }).then(function (r) {
          otpOut.textContent = r.otp || ''; if (!r.otp && r.message) toast(r.message, true);
        }).catch(fail);
      }, text: t('generate') })), otpOut));
    // devices
    var list = h('div', { class: 'list' });
    wrap.appendChild(h('section', { class: 'wide' }, h('h2', { text: t('devices') }), h('div', { class: 'row end' },
      h('button', { class: 'nt-btn btn sm danger', onclick: function () {
        if (confirm(t('confirm_unpair_all'))) api('/api/clients/unpair-all', {}).then(loadDevices).catch(fail);
      }, text: t('unpair_all') })), list));
    function loadDevices() {
      api('/api/clients/list').then(function (r) {
        clear(list);
        var certs = r.named_certs || [];
        if (!certs.length) { list.appendChild(h('div', { class: 'muted', text: t('no_devices') })); return; }
        certs.forEach(function (c) {
          list.appendChild(h('div', { class: 'item' },
            h('div', { class: 'cover round', 'aria-hidden': 'true', text: (c.name || '?').slice(0, 1).toUpperCase() }),
            h('div', { class: 'what' }, h('div', { class: 't' }, c.name || c.uuid, c.connected ? h('span', { class: 'pill ok', style: 'margin-left:8px', text: t('online') }) : null),
              h('div', { class: 's', text: [c.display_mode, c.always_use_virtual_display ? t('virtual_display') : ''].filter(Boolean).join(' · ') })),
            h('div', { class: 'row acts' },
            c.connected ? h('button', { class: 'nt-btn btn sm', onclick: function () { api('/api/clients/disconnect', { uuid: c.uuid }).then(loadDevices).catch(fail); }, text: t('disconnect') }) : null,
            h('button', { class: 'nt-btn btn sm', onclick: function () { editDevice(c); }, text: t('edit_profile') }),
            h('button', { class: 'nt-btn btn sm danger', onclick: function () {
              if (confirm(t('confirm_unpair', c.name))) api('/api/clients/unpair', { uuid: c.uuid }).then(loadDevices).catch(fail);
            }, text: t('unpair') }))));
        });
      }).catch(fail);
    }
    function editDevice(c) {
      var m = { name: c.name, display_mode: c.display_mode || '', perm: Number(c.perm) || 0, allow_client_commands: !!c.allow_client_commands,
        always_use_virtual_display: !!c.always_use_virtual_display, enable_legacy_ordering: !!c.enable_legacy_ordering };
      var body = h('div', null,
        field(t('name'), null, h('input', { type: 'text', value: m.name, oninput: function (e) { m.name = e.target.value; } })),
        field(t('display_mode'), t('display_mode_help'), h('input', { type: 'text', value: m.display_mode, placeholder: '1920x1080x60', oninput: function (e) { m.display_mode = e.target.value; } })),
        linux ? null : field(t('always_vd'), null, sw(m.always_use_virtual_display, function (v) { m.always_use_virtual_display = v; }, t('always_vd'))),
        field(t('allow_cmds'), null, sw(m.allow_client_commands, function (v) { m.allow_client_commands = v; }, t('allow_cmds'))),
        field(t('legacy_order'), null, sw(m.enable_legacy_ordering, function (v) { m.enable_legacy_ordering = v; }, t('legacy_order'))),
        field(t('permissions'), null, h('div', { class: 'row' }, PERMS.map(function (p) {
          var cb = h('input', { type: 'checkbox', checked: (m.perm & p[1]) !== 0, onchange: function () { m.perm = cb.checked ? (m.perm | p[1]) : (m.perm & ~p[1]); } });
          return h('label', { class: 'perm small' }, cb, lang === 'ko' ? p[3] : p[2]);
        }))));
      modal(t('edit_profile') + ' · ' + c.name, body, function (close) {
        return [h('button', { class: 'nt-btn btn quiet', onclick: close, text: t('cancel') }),
          h('button', { class: 'nt-btn btn primary', onclick: function () {
            api('/api/clients/update', Object.assign({ uuid: c.uuid }, m)).then(function () { close(); toast(t('done')); loadDevices(); }).catch(fail);
          }, text: t('save') })];
      });
    }
    loadDevices();
    return shell(t('pair'), null, wrap);
  }

  function field(label, help, control, key) {
    return h('div', { class: 'field' }, h('div', null, h('label', { text: label }), help ? h('div', { class: 'help', text: help }) : null, key ? h('div', { class: 'key', text: key }) : null), h('div', null, control));
  }

  /* ── Apps ── */
  function pageApps() {
    var list = h('div', { class: 'list' });
    var data = { apps: [] };
    function load() {
      api('/api/apps').then(function (r) { data = r; draw(); }).catch(fail);
    }
    function draw() {
      clear(list);
      (data.apps || []).forEach(function (a, i) {
        var running = data.current_app && a.uuid === data.current_app;
        list.appendChild(h('div', { class: 'item' },
          h('div', { class: 'cover', 'aria-hidden': 'true', text: (a.name || '?').slice(0, 1).toUpperCase() }),
          h('div', { class: 'what' }, h('div', { class: 't' }, a.name, running ? h('span', { class: 'pill ok', style: 'margin-left:8px', text: t('running') }) : null),
            h('div', { class: 's mono', text: a.cmd || (a.detached && a.detached.length ? a.detached[0] : 'Desktop') })),
          h('div', { class: 'row acts' },
          h('button', { class: 'nt-btn btn sm quiet', 'aria-label': t('up'), disabled: i === 0, onclick: function () { move(i, -1); }, text: '↑' }),
          h('button', { class: 'nt-btn btn sm quiet', 'aria-label': t('down'), disabled: i === data.apps.length - 1, onclick: function () { move(i, 1); }, text: '↓' }),
          h('button', { class: 'nt-btn btn sm', onclick: function () { api('/api/apps/launch', { uuid: a.uuid }).then(function () { toast(t('done')); load(); }).catch(fail); }, text: t('launch') }),
          h('button', { class: 'nt-btn btn sm', onclick: function () { edit(a); }, text: t('edit') }),
          h('button', { class: 'nt-btn btn sm danger', onclick: function () {
            if (confirm(t('confirm_delete', a.name))) api('/api/apps/delete', { uuid: a.uuid }).then(load).catch(fail);
          }, text: t('del') }))));
      });
    }
    function move(i, d) {
      var arr = data.apps.slice(); var x = arr[i]; arr[i] = arr[i + d]; arr[i + d] = x;
      api('/api/apps/reorder', { order: arr.map(function (a) { return a.uuid; }) }).then(load).catch(fail);
    }
    function edit(a) {
      var m = JSON.parse(JSON.stringify(a || { name: '', cmd: '' }));
      var lines = function (arr) { return (arr || []).join('\n'); };
      var prepText = (m['prep-cmd'] || []).map(function (p) { return (p.do || '') + (p.undo ? ' | ' + p.undo : ''); }).join('\n');
      var bool = function (k, d) { var v = m[k]; return v === undefined ? d : (v === true || v === 'true'); };
      var body = h('div', null,
        field(t('name'), null, h('input', { type: 'text', value: m.name || '', oninput: function (e) { m.name = e.target.value; } })),
        field(t('command'), null, h('input', { type: 'text', value: m.cmd || '', placeholder: 'C:\\Games\\game.exe', oninput: function (e) { m.cmd = e.target.value; } })),
        field(t('working_dir'), null, h('input', { type: 'text', value: m['working-dir'] || '', oninput: function (e) { m['working-dir'] = e.target.value; } })),
        field(t('detached'), null, h('textarea', { value: lines(m.detached), oninput: function (e) { m.detached = e.target.value.split('\n').filter(Boolean); } })),
        field(t('prep'), t('prep_help'), h('textarea', { value: prepText, oninput: function (e) {
          m['prep-cmd'] = e.target.value.split('\n').filter(Boolean).map(function (l) { var p = l.split('|'); return { do: p[0].trim(), undo: (p[1] || '').trim(), elevated: false }; });
        } })),
        field(t('cover'), null, h('input', { type: 'text', value: m['image-path'] || '', oninput: function (e) { m['image-path'] = e.target.value; } })),
        linux ? null : field(t('use_vd'), null, sw(bool('virtual-display', false), function (v) { m['virtual-display'] = v; })),
        linux ? null : field(t('scale'), null, h('input', { type: 'number', min: '20', max: '200', value: m['scale-factor'] || 100, oninput: function (e) { m['scale-factor'] = Number(e.target.value) || 100; } })),
        field(t('run_admin'), null, sw(bool('elevated', false), function (v) { m.elevated = v; })),
        field(t('auto_detach'), null, sw(bool('auto-detach', true), function (v) { m['auto-detach'] = v; })),
        field(t('wait_all'), null, sw(bool('wait-all', true), function (v) { m['wait-all'] = v; })),
        field(t('allow_cmds'), null, sw(bool('allow-client-commands', true), function (v) { m['allow-client-commands'] = v; })),
        field(t('exit_timeout'), null, h('input', { type: 'number', min: '0', value: m['exit-timeout'] != null ? m['exit-timeout'] : 5, oninput: function (e) { m['exit-timeout'] = Number(e.target.value) || 0; } })));
      modal(a ? t('edit') + ' · ' + a.name : t('add_app'), body, function (close) {
        return [h('button', { class: 'nt-btn btn quiet', onclick: close, text: t('cancel') }),
          h('button', { class: 'nt-btn btn primary', onclick: function () {
            if (!m.name) return;
            api('/api/apps', m).then(function () { close(); toast(t('done')); load(); }).catch(fail);
          }, text: t('save') })];
      });
    }
    var hasPlayNow = function () { return (data.apps || []).some(function (a) { return String(a.name).toLowerCase() === 'playnow'; }); };
    load();
    return shell(t('apps'), t('apps_sub'), h('div', null,
      h('div', { class: 'row', style: 'margin-bottom:12px' },
        h('button', { class: 'nt-btn btn primary', onclick: function () { edit(null); }, text: t('add_app') }),
        linux ? null : h('button', { class: 'nt-btn btn', onclick: function () {
          if (hasPlayNow()) { toast(t('done')); return; }
          api('/api/apps', { name: 'PlayNow', cmd: '', 'auto-detach': true, 'wait-all': true, 'allow-client-commands': true }).then(load).catch(fail);
        }, text: t('add_playnow') })),
      list));
  }

  /* ── Streaming settings ── */
  // [key, type, default, options/labels, help-en, help-ko]
  var B = 'bool', SEL = 'select', TXT = 'text', NUM = 'number';
  var TABS = {
    general: [
      ['sunshine_name', TXT, '', null, 'Name devices see for this PC (empty = computer name)', '기기에 보이는 이 PC 의 이름 (비우면 컴퓨터 이름)'],
      ['locale', SEL, 'en', [['en', 'English'], ['ko', '한국어']], 'Language of host messages', '호스트 메시지 언어'],
      ['system_tray', B, 'true', null, 'Show the tray icon', '알림 영역 아이콘 표시'],
      ['hide_tray_controls', B, 'false', null, 'Hide restart/quit in the tray menu', '트레이 메뉴의 다시 시작·끝내기 숨기기'],
      ['enable_pairing', B, 'true', null, 'Allow new devices to pair', '새 기기 페어링 허용'],
      ['enable_discovery', B, 'true', null, 'Let devices find this PC on the network (mDNS)', '네트워크에서 기기가 이 PC 를 찾게 하기 (mDNS)'],
      ['min_log_level', SEL, '2', [['0', 'Verbose'], ['1', 'Debug'], ['2', 'Info'], ['3', 'Warning'], ['4', 'Error'], ['5', 'Fatal'], ['6', 'None']], 'How much the log records', '로그에 남길 정도'],
      ['notify_pre_releases', B, 'false', null, 'Tell me about pre-releases', '사전 출시 알림 받기'],
      ['envvar_compatibility_mode', B, 'false', null, 'Integer FPS in SUNSHINE_CLIENT_FPS for old scripts', '예전 스크립트용으로 SUNSHINE_CLIENT_FPS 를 정수로'],
    ],
    video: [
      ['encoder', SEL, '', [['', 'Auto / 자동'], ['nvenc', 'NVIDIA (NVENC)'], ['quicksync', 'Intel (Quick Sync)'], ['amdvce', 'AMD Radeon (AMF)'], ['software', 'Software (CPU) / 소프트웨어']], 'Encoder: NVIDIA, Intel, AMD Radeon or software (CPU)', '인코더: NVIDIA, Intel, AMD 라데온, 소프트웨어(CPU)'],
      ['hevc_mode', SEL, '0', [['0', 'Auto'], ['1', 'Off'], ['2', 'HEVC Main (8-bit)'], ['3', 'HEVC Main10 (HDR)']], 'HEVC (H.265) support offered to devices', '기기에 제공할 HEVC (H.265)'],
      ['av1_mode', SEL, '0', [['0', 'Auto'], ['1', 'Off'], ['2', 'AV1 Main 8-bit'], ['3', 'AV1 Main 10-bit (HDR)']], 'AV1 support offered to devices', '기기에 제공할 AV1'],
      ['capture', SEL, '', [['', 'Auto'], ['ddx', 'Desktop Duplication'], ['wgc', 'Windows.Graphics.Capture']], 'Screen capture method', '화면 캡처 방식'],
      ['max_bitrate', NUM, '0', null, 'Upper limit in Kbps (0 = what the device asks for)', '상한 (Kbps, 0 = 기기 요청대로)'],
      ['minimum_fps_target', NUM, '0', null, 'Keep sending at least this many FPS on static screens (0 = auto)', '화면이 멈춰 있을 때 최소 FPS (0 = 자동)'],
      ['adapter_name', TXT, '', null, 'GPU to use (from tools\\dxgi-info.exe). Empty = automatic', '사용할 GPU (tools\\dxgi-info.exe 참고). 비우면 자동'],
      ['output_name', TXT, '', null, 'Display to capture, e.g. \\\\.\\DISPLAY1. Empty = main display', '캡처할 디스플레이 (예: \\\\.\\DISPLAY1). 비우면 주 디스플레이'],
      ['limit_framerate', B, 'true', null, 'Do not send more frames than requested', '요청보다 많은 프레임을 보내지 않기'],
      ['ignore_encoder_probe_failure', B, 'false', null, 'Start streams even if the encoder test fails', '인코더 시험이 실패해도 스트림 시작'],
    ],
    encoder: [
      ['nvenc_preset', SEL, '1', [['1', 'P1 (fastest)'], ['2', 'P2'], ['3', 'P3'], ['4', 'P4'], ['5', 'P5'], ['6', 'P6'], ['7', 'P7 (best quality)']], 'NVENC quality vs speed', 'NVENC 화질 대 속도'],
      ['nvenc_twopass', SEL, 'quarter_res', [['disabled', 'Off'], ['quarter_res', 'Quarter resolution'], ['full_res', 'Full resolution']], 'NVENC two-pass', 'NVENC 2패스'],
      ['nvenc_spatial_aq', B, 'false', null, 'NVENC spatial AQ', 'NVENC 공간 AQ'],
      ['nvenc_latency_over_power', B, 'true', null, 'Prefer lower latency over power saving', '절전보다 낮은 지연 우선'],
      ['qsv_preset', SEL, 'medium', [['veryfast', 'Very fast'], ['faster', 'Faster'], ['fast', 'Fast'], ['medium', 'Medium'], ['slow', 'Slow'], ['slower', 'Slower'], ['veryslow', 'Very slow']], 'Quick Sync preset', 'Quick Sync 프리셋'],
      ['amd_usage', SEL, 'ultralowlatency', [['transcoding', 'Transcoding'], ['webcam', 'Webcam'], ['lowlatency_high_quality', 'Low latency, high quality'], ['lowlatency', 'Low latency'], ['ultralowlatency', 'Ultra low latency']], 'AMF usage', 'AMF 용도'],
      ['amd_quality', SEL, 'balanced', [['speed', 'Speed'], ['balanced', 'Balanced'], ['quality', 'Quality']], 'AMF quality', 'AMF 화질'],
      ['amd_rc', SEL, 'vbr_latency', [['cqp', 'CQP'], ['vbr_latency', 'VBR latency'], ['vbr_peak', 'VBR peak'], ['cbr', 'CBR']], 'AMF rate control', 'AMF 비트레이트 제어'],
      ['sw_preset', SEL, 'superfast', [['ultrafast', 'ultrafast'], ['superfast', 'superfast'], ['veryfast', 'veryfast'], ['faster', 'faster'], ['fast', 'fast'], ['medium', 'medium']], 'Software (x264/x265) preset', '소프트웨어 인코더 프리셋'],
      ['min_threads', NUM, '2', null, 'Minimum CPU threads for software encoding', '소프트웨어 인코딩 최소 스레드'],
    ],
    display: [
      ['headless_mode', B, 'false', null, 'No monitor attached: always stream through the virtual display', '모니터 없음: 항상 가상 디스플레이로 스트리밍'],
      ['double_refreshrate', B, 'false', null, 'Virtual display runs at twice the requested refresh rate (smoother)', '가상 디스플레이를 요청 주사율의 2배로 (더 부드럽게)'],
      ['isolated_virtual_display_option', B, 'false', null, 'Keep the virtual display separate from the desktop layout', '가상 디스플레이를 데스크톱 배치와 분리'],
      ['fallback_mode', TXT, '', null, 'Mode to use when the device asks for something impossible, e.g. 1920x1080x60', '불가능한 요청일 때 쓸 모드 (예: 1920x1080x60)'],
      ['dd_configuration_option', SEL, 'disabled', [['disabled', 'Leave displays alone'], ['verify_only', 'Only check'], ['ensure_active', 'Turn on the display'], ['ensure_primary', 'Make it primary'], ['ensure_only_display', 'Use only this display']], 'What to do with the physical display during a stream', '스트리밍 중 실제 디스플레이 처리'],
      ['dd_resolution_option', SEL, 'auto', [['disabled', 'Do not change'], ['auto', 'Match the device'], ['manual', 'Fixed (below)']], 'Display resolution during a stream', '스트리밍 중 해상도'],
      ['dd_manual_resolution', TXT, '', null, 'Fixed resolution, e.g. 2560x1440', '고정 해상도 (예: 2560x1440)'],
      ['dd_refresh_rate_option', SEL, 'auto', [['disabled', 'Do not change'], ['auto', 'Match the device'], ['manual', 'Fixed (below)']], 'Refresh rate during a stream', '스트리밍 중 주사율'],
      ['dd_manual_refresh_rate', TXT, '', null, 'Fixed refresh rate, e.g. 120', '고정 주사율 (예: 120)'],
      ['dd_hdr_option', SEL, 'auto', [['disabled', 'Do not change'], ['auto', 'Turn HDR on when the device streams HDR']], 'HDR switching', 'HDR 전환'],
      ['dd_config_revert_delay', NUM, '3000', null, 'Wait before restoring displays (ms)', '디스플레이 복원 전 대기 (ms)'],
      ['dd_config_revert_on_disconnect', B, 'false', null, 'Restore displays as soon as the device disconnects', '기기 연결이 끊기면 바로 디스플레이 복원'],
    ],
    audio: [
      ['stream_audio', B, 'true', null, 'Send audio to the device', '기기로 소리 보내기'],
      ['audio_sink', TXT, '', null, 'Output device to capture (empty = default). See tools\\audio-info.exe', '캡처할 출력 장치 (비우면 기본). tools\\audio-info.exe 참고'],
      ['virtual_sink', TXT, '', null, 'Device to switch to while streaming (mute the PC speakers)', '스트리밍 중 바꿀 장치 (PC 스피커 음소거용)'],
      ['install_steam_audio_drivers', B, 'true', null, 'Install the Steam Streaming Speakers driver', 'Steam Streaming Speakers 드라이버 설치'],
      ['keep_sink_default', B, 'true', null, 'Keep the virtual sink as default after streaming', '스트리밍 후에도 가상 장치를 기본으로 유지'],
      ['auto_capture_sink', B, 'true', null, 'Follow the current default output device', '현재 기본 출력 장치를 따라가기'],
    ],
    input: [
      ['controller', B, 'true', null, 'Allow gamepads', '게임패드 허용'],
      ['gamepad', SEL, 'auto', [['auto', 'Auto'], ['x360', 'Xbox 360'], ['ds4', 'DualShock 4']], 'Virtual gamepad type', '가상 게임패드 종류'],
      ['motion_as_ds4', B, 'true', null, 'Use a DS4 pad when the device has motion sensors', '기기에 모션 센서가 있으면 DS4 로'],
      ['touchpad_as_ds4', B, 'true', null, 'Use a DS4 pad when the device has a touchpad', '기기에 터치패드가 있으면 DS4 로'],
      ['ds4_back_as_touchpad_click', B, 'true', null, 'Back/Select acts as touchpad click on DS4', 'DS4 에서 뒤로/선택 = 터치패드 클릭'],
      ['back_button_timeout', NUM, '-1', null, 'Hold Back this long (ms) to press Guide (-1 = off)', '뒤로를 이만큼(ms) 누르면 가이드 버튼 (-1 = 끔)'],
      ['keyboard', B, 'true', null, 'Allow keyboard', '키보드 허용'],
      ['key_repeat_delay', NUM, '500', null, 'Key repeat delay (ms)', '키 반복 지연 (ms)'],
      ['key_rightalt_to_key_win', B, 'false', null, 'Right Alt sends the Windows key', '오른쪽 Alt = Windows 키'],
      ['always_send_scancodes', B, 'true', null, 'Send scan codes (better game compatibility)', '스캔 코드 보내기 (게임 호환성)'],
      ['mouse', B, 'true', null, 'Allow mouse', '마우스 허용'],
      ['high_resolution_scrolling', B, 'true', null, 'Smooth scrolling', '부드러운 스크롤'],
      ['native_pen_touch', B, 'true', null, 'Native pen and touch', '네이티브 펜 · 터치'],
      ['forward_rumble', B, 'true', null, 'Send rumble to the device', '진동을 기기로 보내기'],
      ['enable_input_only_mode', B, 'true', null, 'Offer an input-only app (use the device as a controller)', '입력 전용 앱 제공 (기기를 컨트롤러로)'],
    ],
    network: [
      ['port', NUM, '47989', null, 'Base port (others are offsets from it)', '기본 포트 (다른 포트는 여기서 계산)'],
      ['address_family', SEL, 'ipv4', [['ipv4', 'IPv4'], ['both', 'IPv4 + IPv6']], 'IP versions', 'IP 버전'],
      ['upnp', B, 'false', null, 'Open router ports automatically (UPnP) for streaming outside home', '집 밖 스트리밍용 공유기 포트 자동 열기 (UPnP)'],
      ['origin_web_ui_allowed', SEL, 'pc', [['pc', 'This PC only'], ['lan', 'Home network'], ['wan', 'Anywhere']], 'Who can open this page', '이 페이지를 열 수 있는 곳'],
      ['external_ip', TXT, '', null, 'Public IP to advertise (empty = automatic)', '알릴 공인 IP (비우면 자동)'],
      ['lan_encryption_mode', SEL, '0', [['0', 'Off'], ['1', 'When supported'], ['2', 'Required']], 'Encryption at home', '집 안 암호화'],
      ['wan_encryption_mode', SEL, '1', [['0', 'Off'], ['1', 'When supported'], ['2', 'Required']], 'Encryption outside home', '집 밖 암호화'],
      ['ping_timeout', NUM, '10000', null, 'Drop a silent device after (ms)', '응답 없는 기기를 끊기까지 (ms)'],
      ['fec_percentage', NUM, '20', null, 'Error correction overhead (%)', '오류 정정 여유분 (%)'],
    ],
    playnow: [
      ['playnow_home_mode', SEL, 'desktop', [['desktop', 'Desktop & PlayNow apps'], ['always', 'Every app'], ['never', 'Never']], 'When a device connects, open the PlayNow console home on this PC', '기기가 연결되면 이 PC 에서 PlayNow 콘솔 홈 열기'],
      ['playnow_now_control', B, 'true', null, 'Let paired PlayNow devices open and run this PC\'s other Now apps (MemNow, TaskNow…)', '페어링한 PlayNow 기기가 이 PC 의 다른 Now 앱(MemNow · TaskNow 등)을 열고 명령 실행'],
      ['playnow_match_resolution', B, 'true', null, 'Switch the PC to the device resolution and refresh rate (skipped with a virtual display; restored on disconnect)', 'PC 해상도·주사율을 기기에 맞추기 (가상 디스플레이일 때 생략, 끊으면 복원)'],
      ['playnow_exe_path', TXT, '', null, 'Path to PlayNow.exe (empty = find automatically)', 'PlayNow.exe 경로 (비우면 자동으로 찾기)'],
    ],
  };
  var TAB_ORDER = ['general', 'video', 'encoder', 'display', 'audio', 'input', 'network', 'playnow', 'look', 'advanced'];
  var META = { status: 1, platform: 1, version: 1, vdisplayStatus: 1 };

  /** The settings of a tab that exist on the host's system. */
  function settingsOf(tab) {
    if (!linux) return TABS[tab];
    return TABS[tab].filter(function (d) { return X.settings[d[0]] !== null; }).map(function (d) {
      var o = X.settings[d[0]];
      return o ? [d[0], d[1], o[0], o[1], o[2], o[3]] : d;
    }).concat(X.extra[tab] || []);
  }

  function pageConfig() {
    var tab = (location.hash || '#general').slice(1);
    var order = TAB_ORDER.filter(function (k) { return !linux || X.hideTabs.indexOf(k) < 0; });
    if (order.indexOf(tab) < 0) tab = 'general';
    var cfg = {}, dirty = false;
    var body = h('div', { class: 'nt-sec' });
    var bar = h('div', { class: 'nt-dock', hidden: true },
      h('span', { class: 'grow', text: t('unsaved') }),
      h('button', { class: 'nt-btn btn', onclick: function () { save(false); }, text: t('save') }),
      h('button', { class: 'nt-btn btn primary', onclick: function () { save(true); }, text: t('save_restart') }));
    function mark() { dirty = true; bar.hidden = false; }
    function save(restart) {
      var out = {};
      Object.keys(cfg).forEach(function (k) { if (!META[k] && cfg[k] !== '' && cfg[k] != null) out[k] = String(cfg[k]); });
      api('/api/config', out).then(function () {
        dirty = false; bar.hidden = true;
        if (restart) restartHost(); else toast(t('saved'));
      }).catch(fail);
    }
    function ownLang(s) { var m = /^(.+) \/ (.*[가-힣].*)$/.exec(s); return m ? m[lang === 'ko' ? 2 : 1] : s; } // "Auto / 자동"
    function control(def) {
      var key = def[0], type = def[1], dflt = def[2], cur = cfg[key];
      var val = cur == null || cur === '' ? dflt : cur;
      if (type === B) return sw(val === 'true' || val === 'enabled' || val === '1', function (v) { cfg[key] = v ? 'true' : 'false'; mark(); }, key);
      if (type === SEL) {
        var sel = h('select', { 'aria-label': key, onchange: function () { cfg[key] = sel.value; mark(); } });
        def[3].forEach(function (o) { sel.appendChild(h('option', { value: o[0], text: ownLang(o[1]) + (o[0] === dflt ? '  · ' + t('default_v') : '') })); });
        sel.value = val; return sel;
      }
      return h('input', { type: type === NUM ? 'number' : 'text', value: cur || '', placeholder: dflt, 'aria-label': key, oninput: function (e) { cfg[key] = e.target.value; mark(); } });
    }
    function drawTab() {
      clear(body);
      if (tab === 'look') { // stays in this browser, so it never needs saving
        var look = h('div'); body.appendChild(look); NowTheme.picker(look, { lang: lang });
        body.appendChild(h('div', { class: 'nt-row' }, h('span', { text: t('language') }), langSeg()));
        return;
      }
      if (tab === 'advanced') {
        body.appendChild(h('p', { class: 'muted', text: t('adv_help') }));
        Object.keys(cfg).filter(function (k) { return !META[k]; }).sort().forEach(function (k) {
          body.appendChild(field(k, null, h('input', { type: 'text', value: cfg[k], oninput: function (e) { cfg[k] = e.target.value; mark(); } })));
        });
        var nk = h('input', { type: 'text', placeholder: 'key' });
        body.appendChild(h('div', { class: 'row', style: 'margin-top:12px' }, nk, h('button', { class: 'nt-btn btn', onclick: function () {
          var k = nk.value.trim(); if (!k) return; if (!(k in cfg)) cfg[k] = ''; drawTab();
        }, text: t('add_key') })));
        return;
      }
      if (linux && tab === 'video') body.appendChild(h('p', { class: 'muted small', text: t('vd_none') }));
      settingsOf(tab).forEach(function (def) {
        body.appendChild(field(lang === 'ko' ? def[5] : def[4], null, control(def), def[0]));
      });
    }
    var tabs = h('div', { class: 'tabs', role: 'tablist' }, order.map(function (k) {
      return h('a', { href: '#' + k, role: 'tab', onclick: function (e) { e.preventDefault(); history.replaceState(null, '', '#' + k); pick(k); }, text: t('t_' + k) });
    }));
    function pick(k) {
      if (order.indexOf(k) < 0) return;
      tab = k;
      Array.prototype.forEach.call(tabs.children, function (c) {
        var on = c.getAttribute('href') === '#' + k; c.className = on ? 'on' : ''; c.setAttribute('aria-selected', String(on));
        if (on && tabs.scrollWidth > tabs.clientWidth) tabs.scrollLeft = c.offsetLeft - tabs.offsetLeft - 40;
      });
      drawTab();
    }
    window.onhashchange = function () { pick(location.hash.slice(1)); };
    api('/api/config').then(function (r) { if (setPlatform(r.platform)) return; cfg = r; pick(tab); }).catch(fail);
    window.onbeforeunload = function () { return dirty ? true : undefined; };
    return shell(t('settings'), null, h('div', { class: 'config' }, tabs, body), bar);
  }

  /* ── Status & logs ── */
  function pageTrouble() {
    var issues = h('div', { class: 'list' });
    var logBox = h('div', { class: 'log', tabindex: '0', 'aria-label': t('logs') });
    var filter = h('input', { type: 'text', placeholder: t('filter'), oninput: drawLog, style: 'max-width:260px' });
    var onlyErr = false, text = '';
    function drawLog() {
      clear(logBox);
      var q = filter.value.toLowerCase();
      text.split(/\r?\n/).forEach(function (line) {
        if (!line) return;
        var cls = /Fatal:|Error:/.test(line) ? 'e' : /Warning:/.test(line) ? 'w' : /Debug:|Verbose:/.test(line) ? 'd' : 'i';
        if (onlyErr && cls !== 'e' && cls !== 'w') return;
        if (q && line.toLowerCase().indexOf(q) < 0) return;
        logBox.appendChild(h('div', { class: cls, text: line }));
      });
      logBox.scrollTop = logBox.scrollHeight;
    }
    function load() {
      api('/api/logs').then(function (txt) { text = txt; drawLog(); }).catch(fail);
      loadIssues(issues, 20);
    }
    load();
    return shell(t('troubleshoot'), null, h('div', { class: 'grid' },
      h('section', { class: 'wide' }, h('h2', { text: t('issues') }), issues),
      h('section', { class: 'wide' },
        h('h2', { text: t('logs') }), h('div', { class: 'row end' }, filter,
          h('label', { class: 'perm small' }, sw(false, function (v) { onlyErr = v; drawLog(); }, t('errors_only')), t('errors_only')),
          h('button', { class: 'nt-btn btn sm', onclick: load, text: t('refresh') })),
        logBox),
      linux ? null : h('section', null, h('h2', { text: t('reset_display') }), h('p', { class: 'muted', text: t('reset_display_help') }),
        h('button', { class: 'nt-btn btn', onclick: function () { api('/api/reset-display-device-persistence', {}).then(function () { toast(t('done')); }).catch(fail); }, text: t('reset_display') })),
      h('section', null, h('h2', { text: t('quick') }), h('div', { class: 'row' },
        h('button', { class: 'nt-btn btn', onclick: restartHost, text: t('restart_host') }),
        h('button', { class: 'nt-btn btn danger', onclick: function () { if (confirm(t('stop_host') + '?')) api('/api/quit', {}).catch(function () {}); }, text: t('stop_host') })))));
  }

  /* ── Account ── */
  function pageAccount() {
    var f = { currentUsername: '', currentPassword: '', newUsername: '', newPassword: '', confirmNewPassword: '' };
    function inp(k, type, label) { return field(label, null, h('input', { type: type, autocomplete: type === 'password' ? 'new-password' : 'username', oninput: function (e) { f[k] = e.target.value; } })); }
    return shell(t('account'), null, h('div', { class: 'grid' },
      h('section', { class: 'wide' }, h('h2', { text: t('acc_login') }),
        inp('currentUsername', 'text', t('current_user')), inp('currentPassword', 'password', t('current_pw')),
        inp('newUsername', 'text', t('new_user')), inp('newPassword', 'password', t('new_pw')), inp('confirmNewPassword', 'password', t('confirm_pw')),
        h('div', { class: 'row', style: 'margin-top:12px' }, h('button', { class: 'nt-btn btn primary', onclick: function () {
          if (f.newPassword !== f.confirmNewPassword) { toast(t('pw_mismatch'), true); return; }
          api('/api/password', f).then(function () { toast(t('done')); setTimeout(function () { location.href = '/login'; }, 1000); }).catch(fail);
        }, text: t('change') }))),
      h('section', { class: 'wide' }, h('h2', { text: t('acc_about') }), h('div', { class: 'muted small', text: t('license') }))));
  }

  /* ── Login / Welcome ── */
  function authCard(title, sub, fields, btn, onsubmit) {
    var form = h('form', { class: 'stack', onsubmit: function (e) { e.preventDefault(); onsubmit(); } }, fields, h('button', { class: 'nt-btn btn primary', type: 'submit', text: btn }));
    return h('div', { class: 'auth' }, h('div', { class: 'nt-box' },
      h('img', { class: 'logo', src: '/assets/icon-192.png', alt: '' }),
      h('h1', { text: title }), sub ? h('p', { class: 'muted', text: sub }) : null, form,
      h('div', { class: 'mini' }, themeSelect(), langSeg())));
  }
  function pageLogin() {
    var u = h('input', { type: 'text', autocomplete: 'username', placeholder: t('username'), 'aria-label': t('username') });
    var p = h('input', { type: 'password', autocomplete: 'current-password', placeholder: t('password'), 'aria-label': t('password') });
    setTimeout(function () { u.focus(); });
    return authCard('PlayNow Host', null, [u, p], t('login'), function () {
      fetch('/api/login', { method: 'POST', credentials: 'same-origin', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ username: u.value, password: p.value }) })
        .then(function (r) {
          if (r.status === 429) return r.json().then(function (j) { toast(t('login_wait').replace('{0}', j.wait), true); p.value = ''; });
          if (!r.ok) throw new Error();
          var redir = new URLSearchParams(location.search).get('redir') || '/';
          if (redir.indexOf('.') === 0) redir = redir.slice(1);
          if (redir.charAt(0) !== '/' || redir.indexOf('//') === 0 || redir.indexOf('\\') >= 0) redir = '/';
          location.href = redir;
        }).catch(function () { toast(t('login_fail'), true); p.value = ''; p.focus(); });
    });
  }
  function pageWelcome() {
    var u = h('input', { type: 'text', autocomplete: 'username', placeholder: t('username'), 'aria-label': t('username') });
    var p = h('input', { type: 'password', autocomplete: 'new-password', placeholder: t('password'), 'aria-label': t('password') });
    var c = h('input', { type: 'password', autocomplete: 'new-password', placeholder: t('confirm_pw'), 'aria-label': t('confirm_pw') });
    return authCard(t('welcome'), t('welcome_sub'), [u, p, c], t('create'), function () {
      if (!u.value || !p.value) return;
      if (p.value !== c.value) { toast(t('pw_mismatch'), true); return; }
      api('/api/password', { newUsername: u.value, newPassword: p.value, confirmNewPassword: c.value })
        .then(function () { location.href = '/login'; }).catch(fail);
    });
  }

  /* ── router ── */
  function render() {
    if (pollTimer) { clearInterval(pollTimer); pollTimer = null; }
    var page = {
      '/': pageOverview, '/pin': pagePair, '/apps': pageApps, '/config': pageConfig,
      '/troubleshooting': pageTrouble, '/password': pageAccount, '/login': pageLogin, '/welcome': pageWelcome,
    }[route] || pageOverview;
    clear(app).appendChild(page());
    document.title = 'PlayNow Host';
  }
  render();
})();
