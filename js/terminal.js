// Lycoris Terminal - Linux-like terminal emulator
(function() {
  'use strict';

  // Virtual filesystem
  const fs = {
    '/': {
      type: 'dir',
      children: {
        'blog.md': { type: 'file', content: 'Welcome to Myosotis blog.\n' },
        'musik': {
          type: 'dir',
          children: {
            'relaksasi.ogg': { type: 'file', content: '[Audio: relaksasi.ogg - 294.5s]' }
          }
        },
        'sistem': {
          type: 'dir',
          children: {
            'info.txt': { type: 'file', content: 'OS: Lycoris Radiata 3.14\nShell: zsh\nUser: Mori\n' },
            'status.log': { type: 'file', content: 'All systems operational.\n' }
          }
        }
      }
    }
  };

  const state = {
    cwd: '/',
    history: [],
    hIdx: -1,
    skip: false,
    volume: 0.8,
    audio: null,
    mp: null
  };

  // DOM elements
  let term, screen, input, promptPath, mp, audio, mpPlay, mpToggle, mpBody;

  function init() {
    term = document.querySelector('.term-window');
    screen = term ? term.querySelector('.term-screen') : null;
    input = term ? term.querySelector('.term-input') : null;
    promptPath = term ? term.querySelector('.tp-path') : null;
    mp = term ? term.parentElement.querySelector('.mp-window') : null;
    
    if (mp) {
      audio = mp.querySelector('.mp-audio');
      mpPlay = mp.querySelector('[data-act="play"]');
      mpToggle = mp.querySelector('[data-act="toggle"]');
      mpBody = mp.querySelector('.mp-body');
    }

    if (input) {
      input.addEventListener('keydown', function(e) {
        if (e.key === 'Enter') {
          e.preventDefault();
          onEnter();
        } else if (e.key === 'ArrowUp') {
          e.preventDefault();
          if (hIdx > 0) {
            hIdx -= 1;
            input.value = history[hIdx];
          }
        } else if (e.key === 'ArrowDown') {
          e.preventDefault();
          if (hIdx < history.length - 1) {
            hIdx += 1;
            input.value = history[hIdx];
          } else {
            hIdx = history.length;
            input.value = '';
          }
        }
      });
    }

    if (mpPlay) {
      mpPlay.addEventListener('click', togglePlay);
    }
    if (mpToggle) {
      mpToggle.addEventListener('click', toggleMP);
    }
    if (audio) {
      audio.volume = volume;
      audio.addEventListener('play', updateMPState);
      audio.addEventListener('pause', updateMPState);
    }

    runBoot();
  }

  function esc(t) {
    return t.replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;');
  }

  function scroll() {
    if (screen) screen.scrollTop = screen.scrollHeight;
  }

  function printOut(text, cls) {
    if (!screen || text === null || text === undefined || text === '') {
      scroll();
      return;
    }
    var div = document.createElement('div');
    div.className = 'term-out' + (cls ? ' ' : cls);
    div.innerHTML = esc(text);
    screen.appendChild(div);
    scroll();
  }

  function printCmdLine(cmd) {
    if (!screen) return;
    var div = document.createElement('div');
    div.className = 'term-out';
    div.innerHTML = promptMarkup() + esc(cmd);
    screen.appendChild(div);
    scroll();
  }

  function promptMarkup() {
    return '[' + '<span class="tp-user">Mori</span><span class="tp-at">@</span><span class="tp-host">LycorisRadiata</span> <span class="tp-path">' + state.cwd + '</span>]$ ';
  }

  function normalize(arg) {
    var base = arg.charAt(0) === '~' ? '/' : state.cwd;
    var rest = arg.charAt(0) === '~' ? arg.slice(1) : arg;
    var segs = (base + '/' + rest).split('/');
    var parts = [];
    for (var i = 0; i < segs.length; i++) {
      var s = segs[i];
      if (!s || s === '.') { continue; }
      if (s === '..') { parts.pop(); } else { parts.push(s); }
    }
    return parts.length ? '/' + parts.join('/') : '/';
  }

  function resolvePath(path) {
    return normalize(path);
  }

  function getNode(path) {
    path = normalize(path);
    var parts = path.split('/').filter(Boolean);
    var node = fs['/'];
    for (var i = 0; i < parts.length; i++) {
      if (!node || node.type !== 'dir' || !node.children) return null;
      node = node.children[parts[i]];
      if (!node) return null;
    }
    return node;
  }

  function entryHtml(name, isDir) {
    if (isDir) {
      return '<span class="t-dir">' + esc(name) + '</span>';
    }
    return '<span class="t-file">' + esc(name) + '</span>';
  }

  function run(cmd) {
    printCmdLine(cmd);
    var parts = cmd.trim().split(/\s+/);
    var name = parts[0];
    var args = parts.slice(1);
    if (!name) { return; }

    switch(name) {
      case 'whoami':
        printOut('Mori');
        break;
      case 'pwd':
        printOut(state.cwd);
        break;
      case 'ls':
        cmdLs(args);
        break;
      case 'cd':
        cmdCd(args);
        break;
      case 'cat':
        cmdCat(args);
        break;
      case 'touch':
        cmdTouch(args);
        break;
      case 'rm':
        cmdRm(args);
        break;
      case 'echo':
        printOut(args.join(' '));
        break;
      case 'play':
        cmdPlay();
        break;
      case 'pause':
        if (audio) { audio.pause(); updateMPState(); printOut('audio: paused'); }
        break;
      case 'stop':
        if (audio) { audio.pause(); audio.currentTime = 0; updateMPState(); printOut('audio: stopped'); }
        break;
      case 'vol':
        cmdVol(args);
        break;
      case 'date':
        printOut(new Date().toString());
        break;
      case 'motto':
        var mottos = [
          'Dubito, ergo cogito, ergo sum.',
          'Memento mori, memento vivere.',
          'Labor omnia vincit improbus.',
          'Amor fati.',
          'Sic itur ad astra.',
          'Audentes fortuna iuvat.'
        ];
        printOut(mottos[Math.floor(Math.random() * mottos.length)]);
        break;
      case 'clear':
        if (screen) screen.innerHTML = '';
        break;
      case 'exit':
        printOut('Leaving already? There is still a story to tell.');
        break;
      case 'sudo':
        printOut('Mori: sudo is not available here. Just be yourself.');
        break;
      case 'neofetch':
        printOut('Mori@LycorisRadiata\n' +
          'OS: a heart that keeps going\n' +
          'Shell: honest\n' +
          'Uptime: 22 hours and still holding on');
        break;
      case 'help':
        printOut('Available commands:\n' +
          '  whoami        who you are\n' +
          '  pwd           current directory\n' +
          '  ls [dir]      list directory contents\n' +
          '  cd <dir>      change directory\n' +
          '  cat <file>    read a file\n' +
          '  touch <file>  create a new file\n' +
          '  rm <file>     remove a file\n' +
          '  echo <text>   repeat the text\n' +
          '  play          play music\n' +
          '  pause         pause playback\n' +
          '  stop          stop playback\n' +
          '  vol up|down   change volume\n' +
          '  date          current date\n' +
          '  motto         a quote\n' +
          '  clear         clear screen\n' +
          '  exit          leave terminal\n' +
          '  sudo          not available\n' +
          '  neofetch      system info');
        break;
      default:
        printOut('zsh: command not found: ' + name);
        break;
    }
  }

  function cmdLs(args) {
    var target = args.length ? normalize(args[0]) : state.cwd;
    var node = getNode(target);
    if (!node) {
      printOut('ls: cannot access ' + args[0] + ': No such file or directory');
      return;
    }
    if (node.type !== 'dir') {
      printOut(entryHtml(target.split('/').pop(), false));
      return;
    }
    var children = Object.keys(node.children || {});
    if (children.length === 0) {
      printOut('');
      return;
    }
    var html = [];
    for (var i = 0; i < children.length; i++) {
      var child = node.children[children[i]];
      html.push(entryHtml(children[i], child.type === 'dir'));
    }
    printOutRaw(html.join('   '));
  }

  function cmdCd(args) {
    if (!args.length) {
      state.cwd = '/';
    } else {
      var t = normalize(args[0]);
      var node = getNode(t);
      if (node && node.type === 'dir') {
        state.cwd = t;
      } else {
        printOut('cd: ' + args[0] + ': No such directory');
        return;
      }
    }
    if (promptPath) promptPath.textContent = state.cwd;
  }

  function cmdCat(args) {
    if (!args.length) {
      printOut('cat: missing operand. Usage: cat <file>');
      return;
    }
    var t = normalize(args[0]);
    var node = getNode(t);
    if (!node) {
      printOut('cat: ' + args[0] + ': No such file');
      return;
    }
    if (node.type !== 'file') {
      printOut('cat: ' + args[0] + ': Is a directory');
      return;
    }
    printOut(node.content);
  }

  function cmdTouch(args) {
    if (!args.length) {
      printOut('touch: missing file operand');
      return;
    }
    var name = args[0];
    var t = state.cwd + '/' + name;
    var parent = state.cwd === '/' ? '/' : state.cwd;
    var parentNode = getNode(parent);
    if (!parentNode || parentNode.type !== 'dir') {
      printOut('touch: cannot create file: No such directory');
      return;
    }
    if (parentNode.children && parentNode.children[name]) {
      printOut('touch: cannot touch \'' + name + '\': File exists');
      return;
    }
    if (!parentNode.children) parentNode.children = {};
    parentNode.children[name] = { type: 'file', content: '' };
    printOut('');
  }

  function cmdRm(args) {
    if (!args.length) {
      printOut('rm: missing operand');
      return;
    }
    var name = args[0];
    var t = normalize(name);
    var parentPath = t.split('/').slice(0, -1).join('/') || '/';
    var parentNode = getNode(parentPath);
    if (!parentNode || parentNode.type !== 'dir' || !parentNode.children) {
      printOut('rm: cannot remove \'' + name + '\': No such file');
      return;
    }
    var childName = t.split('/').pop();
    if (!parentNode.children[childName]) {
      printOut('rm: cannot remove \'' + name + '\': No such file');
      return;
    }
    delete parentNode.children[childName];
    printOut('');
  }

  function cmdVol(args) {
    var arg = args.join(' ').toLowerCase();
    if (arg === 'up' || arg === '+') {
      state.volume = Math.min(1, state.volume + 0.1);
    } else if (arg === 'down' || arg === '-') {
      state.volume = Math.max(0, state.volume - 0.1);
    } else if (arg === 'mute') {
      state.volume = 0;
    } else if (arg === 'max') {
      state.volume = 1;
    } else if (arg !== '' && !isNaN(parseFloat(arg))) {
      state.volume = Math.max(0, Math.min(1, parseFloat(arg) / 100));
    }
    if (audio) audio.volume = state.volume;
    updateMPState();
    printOut('volume: ' + Math.round(state.volume * 100) + '%');
  }

  function cmdPlay() {
    if (audio) {
      if (audio.paused) {
        var p = audio.play();
        if (p && p.catch) { p.catch(function() { updateMPState(); }); }
      } else {
        audio.pause();
      }
    }
    updateMPState();
  }

  function togglePlay() {
    cmdPlay();
  }

  function toggleMP() {
    if (mpBody) {
      var open = mpBody.hidden;
      mpBody.hidden = !open;
      if (mpToggle) mpToggle.textContent = open ? '[^]' : '[v]';
    }
  }

  function updateMPState() {
    if (mpPlay) mpPlay.textContent = audio && audio.paused ? '[>]' : '[||]';
    if (document.querySelector('.mp-state')) {
      document.querySelector('.mp-state').textContent = audio && audio.paused ? 'ready' : 'playing';
    }
  }

  function onEnter() {
    if (!input) return;
    var cmd = input.value;
    input.value = '';
    history.push(cmd);
    hIdx = history.length;
    run(cmd);
  }

  function printOutRaw(html, cls) {
    if (!screen || html === null || html === undefined || html === '') {
      scroll();
      return;
    }
    var div = document.createElement('div');
    div.className = 'term-out' + (cls ? ' ' : cls);
    div.innerHTML = html;
    screen.appendChild(div);
    scroll();
  }

  function runBoot() {
    var boot = [
      { out: 'Lycoris Radiata 3.14 (tty1)' },
      { out: '[ ok ] Mounting filesystems' },
      { out: '[ ok ] Starting music-player' },
      { out: '[ ok ] Starting blogd' },
      { out: '' },
      { cmd: 'whoami', out: 'Mori' },
      { cmd: 'ls', out: '<span class="t-dir">blog.md</span>   <span class="t-dir">musik</span>   <span class="t-dir">sistem</span>', html: true },
      { cmd: 'cat blog.md', out: 'Welcome to Myosotis blog.\n' },
      { out: '' },
      { out: 'Terminal ready. Type help for commands.' }
    ];
    var i = 0;
    function next() {
      if (state.skip || i >= boot.length) { finish(); return; }
      var step = boot[i];
      i += 1;
      if (step.cmd != null) {
        printCmdLine(step.cmd);
        var div = document.createElement('div');
        div.className = 'term-out';
        var span = document.createElement('span');
        div.appendChild(span);
        screen.appendChild(div);
        typing(span, step.cmd, 26, function() {
          if (step.out !== null) {
            if (step.html) { printOutRaw(step.out); } else { printOut(step.out); }
          }
          setTimeout(next, 220);
        });
      } else {
        printOut(step.out, step.dim ? 'dim' : null);
        setTimeout(next, step.out === '' ? 100 : 300);
      }
    }
    next();
  }

  function finish() {
    if (input) {
      input.disabled = false;
      input.focus();
    }
  }

  function typing(el, text, ms, done) {
    var i = 0;
    (function step() {
      if (state.skip || i >= text.length) {
        el.textContent = text;
        if (done) { done(); }
        return;
      }
      i += 1;
      el.textContent = text.slice(0, i);
      scroll();
      setTimeout(step, ms);
    })();
  }

  // Initialize when DOM is ready
  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', init);
  } else {
    init();
  }

})();
