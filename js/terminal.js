/*
 * Lycoris Terminal — JS front-end untuk inti C/WebAssembly (terminal.wasm).
 *
 * Satu skrip untuk SEMUA halaman. Ia mencari setiap `.term-window` di halaman,
 * "menghidupkannya" (progressive enhancement: markup statis tetap terbaca bila
 * JS/WASM gagal), mengambil file .md dari transkrip halaman itu sendiri dan dari
 * /terminal-fs.json (isi content/ Zola), lalu menjalankan perintah lewat wasm.
 *
 * Atribut opsional pada <script>:
 *   data-wasm="…/terminal.wasm"   data-fs="…/terminal-fs.json"
 *
 * Binding JS <-> WASM (tanpa Emscripten glue):
 *   string -> TextEncoder -> term_alloc(n) -> memory.set -> term_exec(ptr,len)
 *   hasil  <- term_out_ptr()/term_out_len() <- TextDecoder   (UTF-8, tidak terpotong)
 */
(function (root) {
  'use strict';

  var TE = typeof TextEncoder !== 'undefined' ? new TextEncoder() : null;
  var TD = typeof TextDecoder !== 'undefined' ? new TextDecoder('utf-8') : null;
  var REQUIRED = ['memory', 'term_begin', 'term_alloc', 'term_init', 'term_set_host', 'term_set_env',
    'term_put', 'term_exec', 'term_out_ptr', 'term_out_len', 'term_action', 'term_cwd', 'term_complete'];
  var JS_CMDS = ['play', 'pause', 'stop', 'vol', 'history'];

  /* ------------------------------------------------------------ util */
  function esc(t) {
    return String(t).replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;');
  }
  function unesc(t) {
    return t.replace(/&lt;/g, '<').replace(/&gt;/g, '>').replace(/&quot;/g, '"').replace(/&#0?39;/g, "'")
      .replace(/&nbsp;/g, ' ').replace(/&amp;/g, '&');
  }

  // ESC[<n>m dari C -> <span class>. Teks selalu di-escape (C tidak pernah mengirim HTML).
  var SGR = { 34: 't-dir', 36: 't-file', 35: 't-audio', 2: 'dim', 31: 't-err' };
  function ansiToHtml(s) {
    var out = '', open = false, re = /\x1b\[(\d+)m/g, last = 0, m;
    while ((m = re.exec(s))) {
      out += esc(s.slice(last, m.index));
      last = re.lastIndex;
      if (open) { out += '</span>'; open = false; }
      var cls = SGR[m[1]];
      if (cls) { out += '<span class="' + cls + '">'; open = true; }
    }
    out += esc(s.slice(last));
    if (open) out += '</span>';
    return out;
  }

  /* ------------------------------------------------------------ Core: binding wasm */
  function Core(instance) {
    this.x = instance.exports;
    for (var i = 0; i < REQUIRED.length; i++) {
      if (!(REQUIRED[i] in this.x)) {
        throw new Error('terminal.wasm tidak cocok: export "' + REQUIRED[i] + '" tidak ada (build ulang dengan `make wasm`)');
      }
    }
    this.cols = 60;
    this.x.term_init();
  }
  Core.prototype._bytes = function () { return new Uint8Array(this.x.memory.buffer); }; // buffer bisa berganti
  Core.prototype._str = function (s) {
    var b = TE.encode(s), p = this.x.term_alloc(b.length + 1);
    if (!p) throw new Error('wasm: kehabisan memori sementara');
    var m = this._bytes(); m.set(b, p); m[p + b.length] = 0;
    return { p: p, n: b.length };
  };
  Core.prototype._read = function (p, n) { return TD.decode(this._bytes().subarray(p, p + n)); };
  Core.prototype._env = function () {
    this.x.term_set_env(this.cols, Date.now(), -new Date().getTimezoneOffset());
  };
  Core.prototype.setHost = function (h) {
    this.x.term_begin(); var a = this._str(h); this.x.term_set_host(a.p, a.n);
  };
  Core.prototype.put = function (path, data, prot) {
    this.x.term_begin(); this._env();
    var a = this._str(path), b = this._str(data);
    return this.x.term_put(a.p, a.n, b.p, b.n, prot ? 1 : 0);
  };
  Core.prototype.exec = function (line) {
    this.x.term_begin(); this._env();
    var a = this._str(line), status = this.x.term_exec(a.p, a.n);
    return { status: status, action: this.x.term_action(), out: this._read(this.x.term_out_ptr(), this.x.term_out_len()) };
  };
  Core.prototype.cwd = function () {
    this.x.term_begin();
    var p = this.x.term_cwd(), m = this._bytes(), e = p;
    while (m[e]) e++;
    return this._read(p, e - p);
  };
  // -> { word, list[] } ; word = pengganti kata terakhir
  Core.prototype.complete = function (prefix) {
    this.x.term_begin(); var a = this._str(prefix);
    var n = this.x.term_complete(a.p, a.n);
    var lines = this._read(this.x.term_out_ptr(), this.x.term_out_len()).split('\n');
    lines.pop();
    return { count: n, word: lines[0] || '', list: lines.slice(1) };
  };

  // Muat .wasm: instantiateStreaming bila MIME benar, kalau tidak (server salah
  // MIME / streaming tidak ada) jatuh ke arrayBuffer. Error dibuat spesifik.
  var modulePromise = null;
  function loadModule(url) {
    if (modulePromise) return modulePromise;
    modulePromise = new Promise(function (resolve, reject) {
      if (typeof WebAssembly === 'undefined') { reject(new Error('browser ini tidak mendukung WebAssembly')); return; }
      if (typeof fetch === 'undefined') { reject(new Error('fetch() tidak tersedia')); return; }
      fetch(url).then(function (r) {
        if (!r.ok) throw new Error('HTTP ' + r.status + ' saat mengambil ' + url);
        var ct = r.headers.get('content-type') || '';
        var viaBytes = function () {
          return r.arrayBuffer().then(function (b) {
            if (!b.byteLength) throw new Error(url + ' kosong');
            return WebAssembly.compile(b);
          });
        };
        if (WebAssembly.compileStreaming && /application\/wasm/i.test(ct)) {
          var r2 = r.clone();
          return WebAssembly.compileStreaming(r2).catch(function () { return viaBytes(); });
        }
        return viaBytes(); // MIME bukan application/wasm: jangan pakai streaming
      }).then(resolve, function (e) { reject(e instanceof Error ? e : new Error(String(e))); });
    });
    return modulePromise;
  }
  function newCore(url) {
    return loadModule(url).then(function (mod) {
      return new Core(new WebAssembly.Instance(mod, {}));
    });
  }

  /* ------------------------------------------------------------ Markdown Zola -> teks untuk `cat` */
  // Hapus blok <div class="..."> seimbang yang cocok `re`; `repl(block)` memberi gantinya.
  function replaceDivBlocks(s, re, repl) {
    var out = '', pos = 0, m;
    re.lastIndex = 0;
    while ((m = re.exec(s))) {
      var start = m.index, depth = 0, i = start, tag = /<(\/?)div\b[^>]*>/g, t;
      tag.lastIndex = start;
      var end = -1;
      while ((t = tag.exec(s))) {
        depth += t[1] ? -1 : 1;
        if (depth === 0) { end = tag.lastIndex; break; }
      }
      if (end < 0) break;
      out += s.slice(pos, start) + repl(s.slice(start, end));
      pos = end; re.lastIndex = end;
    }
    return out + s.slice(pos);
  }
  // Isi term-window (HTML statis) = konten posting; ambil teks term-out-nya.
  function termBlockText(block) {
    var lines = [], re = /<div class="term-out">([\s\S]*?)<\/div>/g, m;
    while ((m = re.exec(block))) lines.push(unesc(m[1].replace(/<[^>]+>/g, '')));
    return lines.join('\n\n') + '\n';
  }
  function cleanMarkdown(raw) {
    var s = raw.replace(/\r\n/g, '\n');
    s = replaceDivBlocks(s, /<div class="term-window"/g, termBlockText);
    s = replaceDivBlocks(s, /<div class="mp-window"/g, function () { return ''; });
    s = s.replace(/<p class="term-hint">[\s\S]*?<\/p>\n?/g, '');
    s = s.replace(/\n{3,}/g, '\n\n');
    return s.replace(/\s+$/, '') + '\n';
  }

  var fsPromise = null;
  function loadFs(url) {
    if (!url) return Promise.resolve([]);
    if (fsPromise) return fsPromise;
    fsPromise = fetch(url).then(function (r) {
      if (!r.ok) throw new Error('HTTP ' + r.status + ' saat mengambil ' + url);
      return r.json();
    }).then(function (j) { return j.files || []; });
    return fsPromise;
  }

  /* ------------------------------------------------------------ Player (untuk .mp-window di samping terminal) */
  function Player(mp) {
    var self = this;
    this.mp = mp;
    this.audio = mp.querySelector('.mp-audio');
    this.volume = 0.8;
    var q = function (s) { return mp.querySelector(s); };
    this.btnPlay = q('[data-act="play"]'); this.btnToggle = q('[data-act="toggle"]');
    this.body = q('.mp-body'); this.fill = q('.mp-fill'); this.time = q('.mp-time');
    this.vol = q('.mp-vol'); this.state = q('.mp-state'); this.track = q('.mp-track');
    this.name = (q('.mp-title') || {}).textContent || 'audio';
    var a = this.audio;
    if (!a) return;
    a.volume = this.volume;
    ['play', 'pause', 'ended', 'loadedmetadata'].forEach(function (ev) { a.addEventListener(ev, function () { self.update(); }); });
    a.addEventListener('timeupdate', function () {
      var d = self.dur();
      if (d) { if (self.fill) self.fill.style.width = (a.currentTime / d * 100) + '%'; self.update(); }
    });
    mp.addEventListener('click', function (e) {
      var b = e.target.closest ? e.target.closest('[data-act]') : null;
      if (!b) return;
      var act = b.getAttribute('data-act');
      if (act === 'play') self.toggle();
      else if (act === 'vol-down') self.setVol(self.volume - 0.1);
      else if (act === 'vol-up') self.setVol(self.volume + 0.1);
      else if (act === 'toggle' && self.body) {
        var open = self.body.hidden; self.body.hidden = !open; self.btnToggle.textContent = open ? '[^]' : '[v]';
      }
    });
    if (this.track) this.track.addEventListener('click', function (e) {
      var r = this.getBoundingClientRect(), d = self.dur();
      if (d) a.currentTime = (e.clientX - r.left) / r.width * d;
    });
    if (mp.dataset.autoplay !== 'false') {
      this.tryPlay();
      var once = function () {
        ['pointerdown', 'keydown', 'touchstart'].forEach(function (ev) { document.removeEventListener(ev, once); });
        if (a.paused) self.tryPlay();
      };
      ['pointerdown', 'keydown', 'touchstart'].forEach(function (ev) { document.addEventListener(ev, once); });
    }
    this.update();
  }
  Player.prototype.dur = function () {
    var d = this.audio.duration;
    return isFinite(d) && d > 0 ? d : parseFloat(this.audio.getAttribute('data-dur')) || 0;
  };
  function fmt(s) { if (!isFinite(s)) return '0:00'; var m = Math.floor(s / 60), x = Math.floor(s % 60); return m + ':' + (x < 10 ? '0' : '') + x; }
  Player.prototype.update = function () {
    var a = this.audio;
    if (this.btnPlay) this.btnPlay.textContent = a.paused ? '[>]' : '[||]';
    if (this.state) this.state.textContent = a.paused ? 'ready' : 'playing';
    if (this.vol) this.vol.textContent = 'vol ' + Math.round(this.volume * 100) + '%';
    var d = this.dur(); if (d && this.time) this.time.textContent = fmt(a.currentTime) + ' / ' + fmt(d);
  };
  Player.prototype.tryPlay = function () {
    var self = this, p = this.audio.play();
    if (p && p.catch) p.catch(function () { self.update(); });
    this.update();
  };
  Player.prototype.toggle = function () { if (this.audio.paused) this.tryPlay(); else this.audio.pause(); this.update(); };
  Player.prototype.setVol = function (v) { this.volume = Math.max(0, Math.min(1, v)); this.audio.volume = this.volume; this.update(); };

  /* ------------------------------------------------------------ Terminal (satu .term-window) */
  var FILE_ROW = /^[^\s\/]+\.(md|txt)$/i;

  function Terminal(term, cfg) {
    this.term = term; this.cfg = cfg;
    this.screen = term.querySelector('.term-screen');
    this.row = term.querySelector('.term-input-row');
    this.input = term.querySelector('.term-input');
    this.pathEl = term.querySelector('.term-prompt .tp-path');
    this.host = (term.querySelector('.tp-host') || {}).textContent || 'LycorisRadiata';
    this.history = []; this.hIdx = 0; this.draft = '';
    this.cwd = '~'; this.core = null; this.lastTab = ''; this.busy = false;
    this.files = this.harvest();
    this.player = this.findPlayer();
    this.buildInput();
    this.start();
  }

  // File dari transkrip: baris "nama.md" diikuti satu/lebih baris isi.
  Terminal.prototype.harvest = function () {
    var files = [], cur = null, rows = this.screen.querySelectorAll('.term-out');
    for (var i = 0; i < rows.length; i++) {
      var t = rows[i].textContent;
      if (FILE_ROW.test(t.trim()) && rows[i].children.length === 0) { cur = { name: t.trim(), text: [] }; files.push(cur); }
      else if (cur) cur.text.push(t);
    }
    return files.map(function (f) { return { name: f.name, text: f.text.join('\n') + '\n' }; });
  };
  Terminal.prototype.findPlayer = function () {
    var n = this.term.nextElementSibling;
    while (n && !n.classList.contains('term-window')) {
      if (n.classList.contains('mp-window') && !n.getAttribute('data-bound')) { n.setAttribute('data-bound', '1'); return new Player(n); }
      n = n.nextElementSibling;
    }
    return null;
  };

  // Input asli disembunyikan; garis tampilan menggambar teks + kursor blok yang berkedip.
  Terminal.prototype.buildInput = function () {
    var self = this, input = this.input;
    var field = document.createElement('span'); field.className = 'term-field';
    var line = document.createElement('span'); line.className = 'term-line'; line.setAttribute('aria-hidden', 'true');
    this.pre = document.createElement('span'); this.cur = document.createElement('span'); this.cur.className = 'term-cursor';
    this.post = document.createElement('span');
    line.appendChild(this.pre); line.appendChild(this.cur); line.appendChild(this.post);
    input.parentNode.insertBefore(field, input); field.appendChild(line); field.appendChild(input);
    input.disabled = true; input.setAttribute('spellcheck', 'false');
    this.term.classList.add('term-live');
    var sync = function () { self.render(); };
    ['input', 'keyup', 'keydown', 'click', 'select', 'focus', 'blur'].forEach(function (ev) { input.addEventListener(ev, function () { setTimeout(sync, 0); }); });
    document.addEventListener('selectionchange', function () { if (document.activeElement === input) sync(); });
    input.addEventListener('focus', function () { self.term.classList.add('term-focus'); });
    input.addEventListener('blur', function () { self.term.classList.remove('term-focus'); });
    input.addEventListener('keydown', function (e) { self.onKey(e); });
    this.term.addEventListener('click', function () {
      var sel = window.getSelection && window.getSelection();
      if ((!sel || sel.isCollapsed) && !input.disabled) input.focus({ preventScroll: true });
    });
    this.render();
  };
  Terminal.prototype.render = function () {
    var v = this.input.value, p = this.input.selectionStart == null ? v.length : this.input.selectionStart;
    this.pre.textContent = v.slice(0, p);
    var ch = v.charAt(p);
    this.cur.textContent = ch && ch !== '\n' ? ch : ' ';
    this.post.textContent = v.slice(p + 1);
  };

  Terminal.prototype.scroll = function () { this.screen.scrollTop = this.screen.scrollHeight; };
  Terminal.prototype.print = function (text, cls) {
    if (text == null || text === '') return;
    var d = document.createElement('div');
    d.className = 'term-out' + (cls ? ' ' + cls : '');
    d.innerHTML = ansiToHtml(text.replace(/\n$/, ''));
    this.screen.appendChild(d); this.scroll();
  };
  Terminal.prototype.promptHtml = function () {
    return '[<span class="tp-user">Mori</span><span class="tp-at">@</span><span class="tp-host">' + esc(this.host) +
      '</span> <span class="tp-path">' + esc(this.cwd) + '</span>]$ ';
  };
  Terminal.prototype.echo = function (cmd) {
    var d = document.createElement('div'); d.className = 'term-out';
    d.innerHTML = this.promptHtml() + esc(cmd);
    this.screen.appendChild(d); this.scroll();
  };
  Terminal.prototype.setCwd = function (p) { this.cwd = p; if (this.pathEl) this.pathEl.textContent = p; };

  /* --- start: muat wasm, isi filesystem --- */
  Terminal.prototype.start = function () {
    var self = this, cfg = this.cfg;
    this.ready = newCore(cfg.wasm).then(function (core) {
      self.core = core;
      core.setHost(self.host);
      var cols = Math.floor(self.screen.clientWidth / self.charWidth());
      if (cols > 20) core.cols = cols - 1;
      var base = '/home/mori/';
      self.files.forEach(function (f) { core.put(base + f.name, f.text, true); });
      core.put(base + 'Blog/motto.md', 'Amor fati. Love whatever happens, including today.\n', true);
      var mp = self.term.nextElementSibling && self.player ? self.player : null;
      if (mp) {
        var title = mp.name, dur = (mp.time && mp.time.textContent.split('/')[1] || '').trim();
        var desc = mp.mp.getAttribute('data-desc') || '';
        core.put(base + 'Musik/' + title, title + (dur ? ' | ' + dur : '') + (desc ? ' | ' + desc : '') + '\n', true);
      } else core.put(base + 'Musik/.keep', '', true);
      self.setCwd(core.cwd());
      return loadFs(cfg.fs).then(function (list) {
        list.forEach(function (f) { core.put(base + f.path, cleanMarkdown(f.raw), true); });
      }, function (e) {
        self.print('terminal: daftar tulisan (terminal-fs.json) tidak bisa dimuat: ' + e.message, 'dim');
      });
    }).then(function () {
      self.enable();
    }, function (e) {
      self.fallback = true;
      self.print('terminal: inti WebAssembly gagal dimuat (' + e.message + ').', 't-err');
      self.print('terminal: berjalan dalam mode terbatas — ketik help.', 'dim');
      if (root.console) root.console.error('[terminal]', e);
      self.enable();
    });
  };
  Terminal.prototype.charWidth = function () {
    var s = document.createElement('span');
    s.textContent = 'MMMMMMMMMM'; s.style.cssText = 'position:absolute;visibility:hidden;white-space:pre;font:inherit';
    this.screen.appendChild(s); var w = s.getBoundingClientRect().width / 10 || 9; this.screen.removeChild(s); return w;
  };
  Terminal.prototype.enable = function () {
    this.input.disabled = false;
    var coarse = root.matchMedia && root.matchMedia('(pointer: coarse)').matches;
    if (!coarse) this.input.focus({ preventScroll: true });
    this.render();
  };

  /* --- keyboard --- */
  Terminal.prototype.onKey = function (e) {
    var input = this.input, k = e.key;
    if (k !== 'Tab') this.lastTab = '';
    if (k === 'Enter') { e.preventDefault(); this.submit(); }
    else if (k === 'ArrowUp') { e.preventDefault(); this.histMove(-1); }
    else if (k === 'ArrowDown') { e.preventDefault(); this.histMove(1); }
    else if (k === 'Tab') { e.preventDefault(); this.tab(); }
    else if (e.ctrlKey && !e.altKey && !e.metaKey) {
      var key = k.toLowerCase();
      if (key === 'l') { e.preventDefault(); this.screen.innerHTML = ''; }
      else if (key === 'c') { e.preventDefault(); this.echo(input.value + '^C'); input.value = ''; this.hIdx = this.history.length; this.render(); }
      else if (key === 'u') { e.preventDefault(); input.value = input.value.slice(input.selectionStart); input.setSelectionRange(0, 0); this.render(); }
      else if (key === 'a') { e.preventDefault(); input.setSelectionRange(0, 0); this.render(); }
      else if (key === 'e') { e.preventDefault(); input.setSelectionRange(input.value.length, input.value.length); this.render(); }
      else if (key === 'w') {
        e.preventDefault();
        var p = input.selectionStart, v = input.value, s = v.slice(0, p).replace(/\s*\S*$/, '');
        input.value = s + v.slice(p); input.setSelectionRange(s.length, s.length); this.render();
      }
    }
  };
  Terminal.prototype.histMove = function (d) {
    if (!this.history.length) return;
    if (this.hIdx === this.history.length) this.draft = this.input.value;
    var n = this.hIdx + d;
    if (n < 0) n = 0;
    if (n >= this.history.length) { this.hIdx = this.history.length; this.input.value = this.draft; }
    else { this.hIdx = n; this.input.value = this.history[n]; }
    var l = this.input.value.length; this.input.setSelectionRange(l, l); this.render();
  };
  Terminal.prototype.tab = function () {
    if (!this.core) return;
    var input = this.input, pos = input.selectionStart, before = input.value.slice(0, pos), after = input.value.slice(pos);
    var r = this.core.complete(before);
    if (!r.count) return;
    var m = /(?:[^\s|;&\\]|\\.)*$/.exec(before), wstart = before.length - (m ? m[0].length : 0);
    var oldWord = before.slice(wstart), changed = r.word !== oldWord;
    input.value = before.slice(0, wstart) + r.word + after;
    var np = wstart + r.word.length; input.setSelectionRange(np, np);
    if (r.count > 1 && !changed) { // tidak ada kemajuan lagi: tampilkan kandidat
      this.echo(before); this.print(r.list.join('   '));
    }
    this.render();
  };

  /* --- eksekusi --- */
  Terminal.prototype.submit = function () {
    var self = this, line = this.input.value;
    this.input.value = ''; this.render();
    this.echo(line);
    var t = line.trim();
    if (t && this.history[this.history.length - 1] !== line) this.history.push(line);
    this.hIdx = this.history.length; this.draft = '';
    if (!t) return;
    this.ready.then(function () { self.run(t); });
  };
  Terminal.prototype.run = function (t) {
    var parts = t.split(/\s+/), name = parts[0], args = parts.slice(1);
    if (JS_CMDS.indexOf(name) >= 0 && !/[|;&>]/.test(t)) { this.jsCommand(name, args); return; }
    if (this.core) {
      var r;
      try { r = this.core.exec(t); }
      catch (e) { this.print('terminal: error di inti wasm: ' + e.message, 't-err'); return; }
      if (r.action === 1) this.screen.innerHTML = '';
      this.print(r.out);
      this.setCwd(this.core.cwd());
    } else this.fallbackRun(name, args);
  };
  Terminal.prototype.jsCommand = function (name, args) {
    var p = this.player;
    if (name === 'history') {
      this.print(this.history.map(function (h, i) { return ('     ' + (i + 1)).slice(-5) + '  ' + h; }).join('\n'));
      return;
    }
    if (!p || !p.audio) { this.print(name + ': no track on this page'); return; }
    if (name === 'play') {
      if (p.audio.paused) p.tryPlay();
      var self = this;
      setTimeout(function () { self.print('audio: ' + p.name + ' ' + (p.audio.paused ? 'failed to start (browser blocked autoplay?)' : 'playing')); }, 120);
    } else if (name === 'pause') { p.audio.pause(); p.update(); this.print('audio: paused'); }
    else if (name === 'stop') { p.audio.pause(); p.audio.currentTime = 0; p.update(); this.print('audio: stopped'); }
    else if (name === 'vol') {
      var a = args.join(' ').toLowerCase();
      if (a === 'up' || a === '+') p.setVol(p.volume + 0.1);
      else if (a === 'down' || a === '-') p.setVol(p.volume - 0.1);
      else if (a === 'mute') p.setVol(0);
      else if (a === 'max') p.setVol(1);
      else if (a !== '' && !isNaN(parseFloat(a))) p.setVol(parseFloat(a) / 100);
      this.print('volume: ' + Math.round(p.volume * 100) + '%');
    }
  };
  // Mode terbatas bila wasm tidak bisa dimuat: hanya data dari halaman ini.
  Terminal.prototype.fallbackRun = function (name, args) {
    var files = this.files, self = this;
    function find(n) { for (var i = 0; i < files.length; i++) if (files[i].name === n) return files[i]; return null; }
    if (name === 'help') this.print('Limited mode (wasm unavailable): help, ls, cat <file>, echo, pwd, whoami, clear, history');
    else if (name === 'ls') this.print(files.map(function (f) { return '\x1b[36m' + f.name + '\x1b[0m'; }).join('  '));
    else if (name === 'cat') {
      if (!args.length) this.print('cat: missing operand');
      else args.forEach(function (a) { var f = find(a); self.print(f ? f.text : 'cat: ' + a + ': No such file or directory'); });
    }
    else if (name === 'echo') this.print(args.join(' '));
    else if (name === 'pwd') this.print('/home/mori');
    else if (name === 'whoami') this.print('Mori');
    else if (name === 'clear') this.screen.innerHTML = '';
    else this.print('zsh: command not found: ' + name);
  };

  /* ------------------------------------------------------------ boot */
  function boot() {
    var wins = document.querySelectorAll('.term-window');
    if (!wins.length) return; // halaman tanpa terminal: tidak mengunduh wasm sama sekali
    var sc = document.currentScript || root.__termScript, src = (sc && sc.src) || '';
    var base = src.replace(/[^\/?#]*([?#].*)?$/, '');
    var cfg = {
      wasm: (sc && sc.dataset.wasm) || base + 'terminal.wasm',
      fs: (sc && sc.dataset.fs) || ''
    };
    root.LycorisTerminals = [];
    for (var i = 0; i < wins.length; i++) {
      if (wins[i].classList.contains('term-live')) continue;
      root.LycorisTerminals.push(new Terminal(wins[i], cfg));
    }
  }

  var api = { Core: Core, ansiToHtml: ansiToHtml, cleanMarkdown: cleanMarkdown, loadModule: loadModule, newCore: newCore };
  if (typeof module !== 'undefined' && module.exports) { module.exports = api; return; }
  root.LycorisTerminal = api;
  if (typeof document !== 'undefined') {
    root.__termScript = document.currentScript;
    if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', boot);
    else boot();
  }
})(typeof window !== 'undefined' ? window : globalThis);
