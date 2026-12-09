/* Gallery interactions: runs unchanged in a browser and in nanokit (DOM subset only). */
(function () {
  function all(s) { return document.querySelectorAll(s); }
  function on(el, f) { el.addEventListener('click', f); }

  /* Tabs: show one panel at a time. */
  var tabs = all('.tab');
  var panels = all('.panel');
  tabs.forEach(function (t) {
    on(t, function () {
      tabs.forEach(function (o) { o.classList.remove('on'); });
      t.classList.add('on');
      var id = t.getAttribute('data-tab');
      panels.forEach(function (p) { p.classList.toggle('hidden', p.id !== id); });
    });
  });

  /* Switches and checkboxes toggle on click. */
  all('.switch').forEach(function (s) { on(s, function () { s.classList.toggle('on'); }); });
  all('.check').forEach(function (c) {
    on(c, function () { var v = c.classList.toggle('on'); c.textContent = v ? '✓' : ''; });
  });

  /* Radios and the segmented control: exactly one selected. */
  function group(items) {
    items.forEach(function (i) {
      on(i, function () { items.forEach(function (o) { o.classList.remove('on'); }); i.classList.add('on'); });
    });
  }
  group(all('#radios .radio'));
  group(all('#seg .segi'));

  /* Buttons tab: click counter, stepper, progress. */
  var n = 0;
  on(document.getElementById('count'), function () {
    n++;
    document.getElementById('count').textContent = 'Clicked ' + n + (n === 1 ? ' time' : ' times');
  });
  var v = 3;
  function step(d) { v = Math.max(0, Math.min(10, v + d)); document.getElementById('stepval').textContent = String(v); }
  on(document.getElementById('minus'), function () { step(-1); });
  on(document.getElementById('plus'), function () { step(1); });
  var pct = 30;
  on(document.getElementById('bump'), function () {
    pct = pct >= 100 ? 0 : pct + 10;
    document.getElementById('prog').style.width = pct + '%';
  });
})();
