(function () {
  function el(id) { return document.getElementById(id); }

  function showPlaying(on) { el('play').textContent = on ? 'Pause' : 'Play'; }

  el('play').addEventListener('click', function () { showPlaying(nanokit.call('scene.play')); });
  el('less').addEventListener('click', function () { nanokit.call('scene.lamp', -0.5); });
  el('more').addEventListener('click', function () { nanokit.call('scene.lamp', 0.5); });
  function showPresent(name) { el('present').textContent = name; }
  showPresent(nanokit.call('scene.present', 0));
  el('present').addEventListener('click', function () { showPresent(nanokit.call('scene.present', 1)); });
  nanokit.on('playing', showPlaying);
  nanokit.on('stats', function (s) { el('fps').textContent = String(s.fps); });

  var g = nanokit.call('scene.gpu');
  el('gpu').textContent = (g.astc ? 'ASTC ' : '') + (g.bc ? 'BC ' : '') + g.textures + ' textures';

  for (var i = 1; i <= 40; i++) {
    var d = document.createElement('div');
    d.className = 'item';
    d.textContent = 'Row ' + i;
    el('list').appendChild(d);
  }

  /* Only iOS sends this, where there is no window to work */
  nanokit.on('safearea', function (i) {
    document.querySelectorAll('.desktop').forEach(function (e) { e.style.display = 'none'; });
    el('hud').style.paddingTop = Math.max(16, i.top) + 'px';
    el('hud').style.paddingLeft = Math.max(16, i.left) + 'px';
  });
})();
