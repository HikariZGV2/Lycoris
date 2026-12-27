// Pemutar MP3: satu script untuk semua .mp-window
(function () {
  'use strict';

  function fmt(s) {
    if (!isFinite(s)) return '0:00';
    var ss = Math.floor(s % 60);
    return Math.floor(s / 60) + ':' + (ss < 10 ? '0' : '') + ss;
  }

  function setup(mp) {
    var audio = mp.querySelector('.mp-audio');
    if (!audio) return;
    var q = function (sel) { return mp.querySelector(sel); };
    var play = q('[data-act="play"]'), toggle = q('[data-act="toggle"]');
    var body = q('.mp-body'), fill = q('.mp-fill'), time = q('.mp-time');
    var vol = q('.mp-vol'), state = q('.mp-state'), track = q('.mp-track');
    var volume = 0.8;
    audio.volume = volume;

    function duration() {
      var d = audio.duration;
      return isFinite(d) && d > 0 ? d : parseFloat(audio.getAttribute('data-dur')) || 0;
    }

    function update() {
      if (play) play.textContent = audio.paused ? '[>]' : '[||]';
      if (state) state.textContent = audio.error ? 'error' : audio.paused ? 'ready' : 'playing';
      if (vol) vol.textContent = 'vol ' + Math.round(volume * 100) + '%';
      var d = duration();
      if (d && fill) fill.style.width = (audio.currentTime / d * 100) + '%';
      if (d && time) time.textContent = fmt(audio.currentTime) + ' / ' + fmt(d);
    }

    function start() {
      var p = audio.play();
      if (p && p.catch) p.catch(update);
    }

    ['play', 'pause', 'ended', 'loadedmetadata', 'timeupdate', 'error'].forEach(function (ev) {
      audio.addEventListener(ev, update);
    });

    mp.addEventListener('click', function (e) {
      var btn = e.target.closest('[data-act]');
      if (!btn) return;
      var act = btn.getAttribute('data-act');
      if (act === 'play') { if (audio.paused) start(); else audio.pause(); }
      else if (act === 'toggle' && body) {
        body.hidden = !body.hidden;
        btn.textContent = body.hidden ? '[v]' : '[^]';
      } else if (act === 'vol-down' || act === 'vol-up') {
        volume = Math.max(0, Math.min(1, volume + (act === 'vol-up' ? 0.1 : -0.1)));
        audio.volume = volume;
        update();
      }
    });

    if (track) track.addEventListener('click', function (e) {
      var r = track.getBoundingClientRect(), d = duration();
      if (d && r.width) audio.currentTime = (e.clientX - r.left) / r.width * d;
    });

    if (mp.dataset.autoplay !== 'false') {
      // Browser biasanya memblokir autoplay sampai ada interaksi pertama
      var events = ['click', 'keydown'];
      var first = function (e) {
        events.forEach(function (ev) { document.removeEventListener(ev, first, true); });
        // Klik di dalam player ditangani tombolnya sendiri (supaya tidak play lalu langsung pause)
        if (!mp.contains(e.target) && audio.paused) start();
      };
      events.forEach(function (ev) { document.addEventListener(ev, first, true); });
      start();
    }
  }

  document.querySelectorAll('.mp-window').forEach(setup);
})();
