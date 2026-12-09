/* nanokit web glue: the same `nanokit.call` / `nanokit.on` API as the desktop build, backed by the
   WASM core, plus a stub of the standard viewport interface (HTML5 canvas + WebGPU).
   Load as a classic script (the web build does this for you). The page's own scripts are held back
   (type="text/nk-defer", rewritten at build time) until the core is ready, so they can call
   nanokit.call synchronously exactly like on desktop. */
(function () {
  'use strict';
  var base = document.currentScript ? document.currentScript.src.replace(/[^/]*$/, '') : '';
  var core = null;
  var subs = {};

  var bridge = {
    call: function (name, args) {
      if (!core) { throw new Error('nanokit.call: core not ready yet'); }
      var json = args === undefined ? 'null' : (typeof args === 'string' ? args : JSON.stringify(args));
      var st = core.ccall('nk_web_call', 'number', ['string', 'string'], [String(name), json]);
      if (st === 2) { throw new ReferenceError("nanokit.call: unknown command '" + name + "'"); }
      return st === 1 ? JSON.parse(core.ccall('nk_web_result', 'string', [], [])) : undefined;
    },
    on: function (event, cb) {
      var a = subs[event] || (subs[event] = []);
      a.push(cb);
      return function () { var i = a.indexOf(cb); if (i >= 0) { a.splice(i, 1); } };
    },
    _emit: function (event, json) {
      var v = json == null ? undefined : JSON.parse(json);
      (subs[event] || []).slice().forEach(function (f) {
        try { f(v); } catch (e) { console.error(e); }
      });
    }
  };

  /* Standard viewport (stub): a canvas that owns a WebGPU device/context. The desktop build
     provides the same shape over a native WebGPU layer. */
  function createViewport(canvas) {
    var vp = {
      canvas: canvas, device: null, context: null, format: null,
      init: function () {
        if (!navigator.gpu) { return Promise.resolve(false); }
        return navigator.gpu.requestAdapter().then(function (adapter) {
          if (!adapter) { return false; }
          return adapter.requestDevice().then(function (device) {
            vp.device = device;
            vp.context = canvas.getContext('webgpu');
            vp.format = navigator.gpu.getPreferredCanvasFormat();
            vp.context.configure({ device: device, format: vp.format, alphaMode: 'opaque' });
            return true;
          });
        }).catch(function () { return false; });
      },
      resize: function (w, h, dpr) {
        dpr = dpr || 1;
        canvas.width = Math.max(1, Math.round(w * dpr));
        canvas.height = Math.max(1, Math.round(h * dpr));
      },
      clear: function (r, g, b, a) {
        var enc = vp.device.createCommandEncoder();
        enc.beginRenderPass({ colorAttachments: [{
          view: vp.context.getCurrentTexture().createView(),
          clearValue: { r: r, g: g, b: b, a: a === undefined ? 1 : a },
          loadOp: 'clear', storeOp: 'store' }] }).end();
        vp.device.queue.submit([enc.finish()]);
      },
      onframe: function (cb) {
        var last = performance.now();
        (function tick(t) { cb(vp, (t - last) / 1000); last = t; requestAnimationFrame(tick); })(last);
      }
    };
    return vp;
  }

  function runDeferredScripts() {
    var list = Array.prototype.slice.call(document.querySelectorAll('script[type="text/nk-defer"]'));
    return list.reduce(function (p, old) {
      return p.then(function () {
        return new Promise(function (resolve) {
          var s = document.createElement('script');
          if (old.src) { s.src = old.src; s.onload = s.onerror = resolve; } else { s.textContent = old.textContent; }
          old.parentNode.replaceChild(s, old);
          if (!old.src) { resolve(); }
        });
      });
    }, Promise.resolve());
  }

  var ready = new Promise(function (resolve, reject) {
    var s = document.createElement('script');
    s.src = base + 'nanokit_app.js';
    s.onerror = function () { reject(new Error('cannot load nanokit_app.js')); };
    s.onload = function () {
      window.NanokitApp({ locateFile: function (f) { return base + f; } }).then(function (m) { core = m; m.ccall('nk_web_app_init', null, [], []); resolve(m); }, reject);
    };
    document.head.appendChild(s);
  });
  var domReady = document.readyState === 'loading'
    ? new Promise(function (r) { document.addEventListener('DOMContentLoaded', r); })
    : Promise.resolve();

  bridge.ready = Promise.all([ready, domReady]).then(runDeferredScripts);
  bridge.createViewport = createViewport;
  window.nanokit = bridge;
  bridge.ready.catch(function (e) { console.error(e); });
})();
