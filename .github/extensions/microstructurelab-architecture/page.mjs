import http from 'node:http';

function html(view) {
  const current = view === 'current';
  return `<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>MicrostructureLab Architecture</title>
  <style>
    :root { color-scheme: dark; --bg:#0b1020; --panel:#111827; --line:#334155; --cyan:#22d3ee; --green:#4ade80; --amber:#fbbf24; --text:#e5e7eb; }
    * { box-sizing:border-box } body { margin:0; background:var(--bg); color:var(--text); font:14px/1.45 system-ui,sans-serif }
    header { position:sticky; top:0; z-index:2; display:flex; align-items:center; justify-content:space-between; gap:16px; padding:14px 20px; background:#0b1020e8; border-bottom:1px solid var(--line); backdrop-filter:blur(10px)}
    h1 { margin:0; font-size:18px } .tabs { display:flex; gap:6px } button { border:1px solid var(--line); border-radius:8px; background:#111827; color:var(--text); padding:8px 12px; cursor:pointer }
    button[aria-selected="true"] { border-color:var(--cyan); box-shadow:0 0 0 1px var(--cyan) inset }
    main { min-height:calc(100vh - 65px); padding:24px; overflow:auto } .view { min-width:980px }
    .section { border:1px solid var(--line); border-radius:14px; padding:16px; background:#111827a8 }
    .section h2 { margin:0 0 12px; font-size:12px; letter-spacing:.12em; text-transform:uppercase; color:#94a3b8 }
    .row { display:flex; align-items:center; justify-content:center; gap:14px } .node { width:180px; min-height:72px; display:flex; align-items:center; justify-content:center; text-align:center; border:1px solid #475569; border-radius:10px; padding:10px; background:#172033; }
    .node strong { display:block; color:white } .node small { color:#94a3b8 } .arrow { color:var(--cyan); font-size:24px } .green { border-color:#166534 } .amber { border-color:#92400e }
    .grid { display:grid; grid-template-columns:1fr 1.4fr 1.5fr 1.1fr; gap:14px }
    .target-grid { display:grid; grid-template-columns:1fr 1fr 1fr 1fr; gap:14px }
    .stack { display:grid; gap:10px } .section .node { width:auto }
    footer { margin-top:14px; color:#94a3b8; text-align:center }
  </style>
</head>
<body>
  <header>
    <h1>MicrostructureLab Architecture</h1>
    <nav class="tabs" aria-label="Diagram view">
      <button id="current" role="tab" aria-selected="${current}">Current implementation</button>
      <button id="target" role="tab" aria-selected="${!current}">Target pipeline</button>
    </nav>
  </header>
  <main><div class="view">${current ? currentView() : targetView()}</div></main>
  <script>
    for (const id of ['current','target']) document.getElementById(id).addEventListener('click', async () => {
      await fetch('/api/view', { method:'POST', headers:{'content-type':'application/json'}, body:JSON.stringify({view:id}) });
      location.reload();
    });
  </script>
</body>
</html>`;
}

function currentView() {
  return `<div class="grid">
    <section class="section"><h2>Build</h2><div class="stack">
      <div class="node"><div><strong>CMake 3.25</strong><small>Presets, strict C++20 flags</small></div></div>
      <div class="node green"><div><strong>GoogleTest</strong><small>Unit and smoke tests</small></div></div>
      <div class="node amber"><div><strong>Google Benchmark</strong><small>Microbenchmarks</small></div></div>
    </div></section>
    <section class="section"><h2>Core primitives</h2><div class="stack">
      <div class="node"><div><strong>core/types.hpp</strong><small>Price, Qty, ID, Side</small></div></div>
      <div class="node"><div><strong>ObjectPool</strong><small>32-byte orders, free list</small></div></div>
      <div class="node"><div><strong>Order index</strong><small>Open addressing / paged direct</small></div></div>
    </div></section>
    <section class="section"><h2>L3 order book</h2><div class="stack">
      <div class="node"><div><strong>ReferenceBook</strong><small>std::map + std::list oracle</small></div></div>
      <div class="arrow" style="text-align:center">↓ differential oracle</div>
      <div class="node green"><div><strong>OrderBook</strong><small>Add, execute, cancel, replace</small></div></div>
      <div class="node"><div><strong>PriceLadder</strong><small>Dense window + sparse fallback</small></div></div>
      <div class="node"><div><strong>LevelBitmap</strong><small>Three-level best-price lookup</small></div></div>
    </div></section>
    <section class="section"><h2>Validation</h2><div class="stack">
      <div class="node green"><div><strong>Unit tests</strong><small>Primitives and ladders</small></div></div>
      <div class="node green"><div><strong>Differential tests</strong><small>Seeded reference comparison</small></div></div>
      <div class="node amber"><div><strong>Benchmarks</strong><small>Add, cancel, replace, mix</small></div></div>
    </div></section>
  </div><footer>Implemented foundation: correctness oracle + cache-dense high-performance order book primitives</footer>`;
}

function targetView() {
  return `<div class="target-grid">
    <section class="section"><h2>Ingest</h2><div class="stack">
      <div class="node"><div><strong>ITCH 5.0</strong><small>File or multicast feed</small></div></div>
      <div class="arrow" style="text-align:center">↓</div>
      <div class="node"><div><strong>Parser</strong><small>Zero-copy, message dispatch</small></div></div>
    </div></section>
    <section class="section"><h2>Native engine</h2><div class="stack">
      <div class="node"><div><strong>SPSC ring</strong><small>Lock-free feed handoff</small></div></div>
      <div class="arrow" style="text-align:center">↓</div>
      <div class="node green"><div><strong>Book shards</strong><small>One writer per stock locate</small></div></div>
      <div class="node"><div><strong>Matching engine</strong><small>Limit, market, IOC, FOK</small></div></div>
      <div class="node"><div><strong>Zobrist hash</strong><small>Deterministic state proof</small></div></div>
    </div></section>
    <section class="section"><h2>Derived state</h2><div class="stack">
      <div class="node"><div><strong>Analytics</strong><small>OFI, micro-price, VPIN</small></div></div>
      <div class="node"><div><strong>Execution simulator</strong><small>Shadow orders and queue position</small></div></div>
      <div class="node"><div><strong>Time index</strong><small>Snapshots and nanosecond seeks</small></div></div>
    </div></section>
    <section class="section"><h2>Delivery</h2><div class="stack">
      <div class="node amber"><div><strong>WebAssembly terminal</strong><small>Time machine and visualization</small></div></div>
      <div class="node amber"><div><strong>Python layer</strong><small>nanobind and notebooks</small></div></div>
      <div class="node amber"><div><strong>Latency telemetry</strong><small>Stage histograms and CI gate</small></div></div>
    </div></section>
  </div><footer>Each arrow is a planned lock-free stage; all replay state is derived from feed time</footer>`;
}

export async function createPage({ getView, setView }) {
  const server = http.createServer((request, response) => {
    if (request.method === 'GET' && request.url === '/') {
      const body = html(getView());
      response.writeHead(200, { 'content-type': 'text/html; charset=utf-8' });
      response.end(body);
      return;
    }
    if (request.method === 'POST' && request.url === '/api/view') {
      let body = '';
      request.on('data', chunk => { body += chunk; });
      request.on('end', () => {
        try {
          const input = JSON.parse(body);
          if (!['current', 'target'].includes(input.view)) {
            response.writeHead(400, { 'content-type': 'application/json' });
            response.end(JSON.stringify({ error: 'invalid_view' }));
            return;
          }
          setView(input.view);
          response.writeHead(200, { 'content-type': 'application/json' });
          response.end(JSON.stringify({ view: input.view }));
        } catch {
          response.writeHead(400, { 'content-type': 'application/json' });
          response.end(JSON.stringify({ error: 'invalid_json' }));
        }
      });
      return;
    }
    response.writeHead(404);
    response.end();
  });

  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(0, '127.0.0.1', resolve);
  });

  const address = server.address();
  if (!address || typeof address === 'string') {
    server.close();
    throw new Error('Canvas server did not bind to an HTTP port');
  }

  return {
    url: `http://127.0.0.1:${address.port}/`,
    close: () => server.close(),
  };
}
