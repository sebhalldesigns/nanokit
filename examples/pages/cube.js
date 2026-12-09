/* Web side of the viewport demo: the same spinning cube as examples/cube.c, drawn with
   WebGPU into the page's <canvas id="view">. On desktop nanokit has no navigator.gpu; the host draws
   the cube natively instead, so this script does nothing there. */
(function () {
  if (typeof navigator === 'undefined' || !navigator.gpu) { return; }
  var canvas = document.getElementById('view');

  var WGSL = [
    'struct U { mvp : mat4x4<f32>, rot : mat4x4<f32> };',
    '@group(0) @binding(0) var<uniform> u : U;',
    'struct VO { @builtin(position) p : vec4<f32>, @location(0) n : vec3<f32>, @location(1) c : vec3<f32> };',
    '@vertex fn vs(@location(0) p : vec3<f32>, @location(1) n : vec3<f32>, @location(2) c : vec3<f32>) -> VO {',
    '  var o : VO; o.p = u.mvp * vec4<f32>(p, 1.0); o.n = (u.rot * vec4<f32>(n, 0.0)).xyz; o.c = c; return o; }',
    '@fragment fn fs(i : VO) -> @location(0) vec4<f32> {',
    '  let l = normalize(vec3<f32>(0.4, 0.7, 0.6));',
    '  let d = max(dot(normalize(i.n), l), 0.0);',
    '  return vec4<f32>(i.c * (0.30 + 0.80 * d), 1.0); }'
  ].join('\n');

  function mul(a, b) {
    var r = new Float32Array(16);
    for (var c = 0; c < 4; c++) for (var row = 0; row < 4; row++) {
      var s = 0;
      for (var k = 0; k < 4; k++) s += a[k * 4 + row] * b[c * 4 + k];
      r[c * 4 + row] = s;
    }
    return r;
  }
  function rotY(a) { var c = Math.cos(a), s = Math.sin(a); return new Float32Array([c,0,-s,0, 0,1,0,0, s,0,c,0, 0,0,0,1]); }
  function rotX(a) { var c = Math.cos(a), s = Math.sin(a); return new Float32Array([1,0,0,0, 0,c,s,0, 0,-s,c,0, 0,0,0,1]); }
  function persp(fovy, aspect, n, f) {
    var t = 1 / Math.tan(fovy / 2), m = new Float32Array(16);
    m[0] = t / aspect; m[5] = t; m[10] = f / (n - f); m[11] = -1; m[14] = n * f / (n - f);
    return m;
  }

  var NRM = [[1,0,0],[-1,0,0],[0,1,0],[0,-1,0],[0,0,1],[0,0,-1]];
  var COL = [[.93,.36,.33],[.95,.60,.25],[.40,.80,.45],[.30,.72,.78],[.38,.55,.95],[.70,.48,.92]];
  var verts = [], idx = [];
  NRM.forEach(function (n, f) {
    var u = n[0] ? [0,1,0] : n[1] ? [0,0,1] : [1,0,0];
    var w = [n[1]*u[2]-n[2]*u[1], n[2]*u[0]-n[0]*u[2], n[0]*u[1]-n[1]*u[0]];
    var sx = [-1,1,1,-1], sy = [-1,-1,1,1];
    for (var k = 0; k < 4; k++) {
      for (var a = 0; a < 3; a++) verts.push(n[a] + u[a]*sx[k] + w[a]*sy[k]);
      verts.push(n[0], n[1], n[2]); verts.push(COL[f][0], COL[f][1], COL[f][2]);
    }
    var b = f * 4; idx.push(b, b+1, b+2, b, b+2, b+3);
  });

  navigator.gpu.requestAdapter().then(function (adapter) {
    return adapter.requestDevice();
  }).then(function (device) {
    var ctx = canvas.getContext('webgpu');
    var format = navigator.gpu.getPreferredCanvasFormat();
    ctx.configure({ device: device, format: format, alphaMode: 'opaque' });
    var vb = device.createBuffer({ size: verts.length * 4, usage: GPUBufferUsage.VERTEX | GPUBufferUsage.COPY_DST });
    device.queue.writeBuffer(vb, 0, new Float32Array(verts));
    var ib = device.createBuffer({ size: 72, usage: GPUBufferUsage.INDEX | GPUBufferUsage.COPY_DST });
    device.queue.writeBuffer(ib, 0, new Uint16Array(idx));
    var ub = device.createBuffer({ size: 128, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
    var mod = device.createShaderModule({ code: WGSL });
    var pipe = device.createRenderPipeline({
      layout: 'auto',
      vertex: { module: mod, entryPoint: 'vs', buffers: [{ arrayStride: 36, attributes: [
        { shaderLocation: 0, offset: 0, format: 'float32x3' },
        { shaderLocation: 1, offset: 12, format: 'float32x3' },
        { shaderLocation: 2, offset: 24, format: 'float32x3' }] }] },
      fragment: { module: mod, entryPoint: 'fs', targets: [{ format: format }] },
      primitive: { cullMode: 'back', frontFace: 'ccw' },
      depthStencil: { format: 'depth32float', depthWriteEnabled: true, depthCompare: 'less' },
      multisample: { count: 4 }
    });
    var bind = device.createBindGroup({ layout: pipe.getBindGroupLayout(0), entries: [{ binding: 0, resource: { buffer: ub } }] });
    var msaa = null, depth = null, tw = 0, th = 0;
    var t0 = performance.now();

    function frame() {
      var dpr = window.devicePixelRatio || 1;
      var w = Math.max(1, Math.round(canvas.clientWidth * dpr)), h = Math.max(1, Math.round(canvas.clientHeight * dpr));
      if (w !== tw || h !== th) {
        canvas.width = tw = w; canvas.height = th = h;
        if (msaa) { msaa.destroy(); depth.destroy(); }
        msaa = device.createTexture({ size: [w, h], sampleCount: 4, format: format, usage: GPUTextureUsage.RENDER_ATTACHMENT });
        depth = device.createTexture({ size: [w, h], sampleCount: 4, format: 'depth32float', usage: GPUTextureUsage.RENDER_ATTACHMENT });
      }
      var t = (performance.now() - t0) / 1000;
      var view = new Float32Array([1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,-7,1]);
      var rot = mul(rotX(0.5 + 0.25 * Math.sin(t * 0.5)), rotY(t * 0.9));
      var mvp = mul(persp(0.62, w / h, 0.1, 50), mul(view, rot));
      var data = new Float32Array(32); data.set(mvp, 0); data.set(rot, 16);
      device.queue.writeBuffer(ub, 0, data);
      var enc = device.createCommandEncoder();
      var pass = enc.beginRenderPass({
        colorAttachments: [{ view: msaa.createView(), resolveTarget: ctx.getCurrentTexture().createView(),
          clearValue: { r: 0.086, g: 0.098, b: 0.125, a: 1 }, loadOp: 'clear', storeOp: 'discard' }],
        depthStencilAttachment: { view: depth.createView(), depthClearValue: 1, depthLoadOp: 'clear', depthStoreOp: 'discard' }
      });
      pass.setPipeline(pipe); pass.setBindGroup(0, bind);
      pass.setVertexBuffer(0, vb); pass.setIndexBuffer(ib, 'uint16'); pass.drawIndexed(36);
      pass.end();
      device.queue.submit([enc.finish()]);
      requestAnimationFrame(frame);
    }
    requestAnimationFrame(frame);
  }).catch(function (e) { console.log('viewport: WebGPU unavailable: ' + e); });
})();
