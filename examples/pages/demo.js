/* Demo: a click counter in JS that also reports to the core through the bridge.
   Runs unchanged in a browser (web build) and in nanokit (desktop). */
(function () {
  var btn = document.getElementById('counter');
  var n = 0;
  btn.addEventListener('click', function () {
    n++;
    var total = n;
    try {
      total = nanokit.call('demo.clicked', { count: n }).total;   /* the core counts too */
    } catch (e) {
      console.warn('no core attached: ' + e.message);
    }
    btn.textContent = 'Clicked ' + total + (total === 1 ? ' time' : ' times');
    btn.classList.toggle('alt', total % 2 === 1);
  });
  if (typeof nanokit !== 'undefined') {
    nanokit.on('demo.total', function (v) { console.log('core says total=' + v.total); });
  }
})();
