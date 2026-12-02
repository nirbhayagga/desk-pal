// The update server (README.md). Boards GET /<channel>/<file> with "Authorization: Bearer <token>".
// The files are this Worker's own static assets (builds/<channel>/, uploaded with it by
// tools/ota_publish.py deploy). wrangler.toml sets run_worker_first, so every request comes here
// before any file is served. A token reads one channel: the TOKENS secret is JSON,
// {"<token>": "<channel>", ...}. The files themselves are checked on the board (a signed
// manifest, SHA-256 for the rest), so the token only keeps the builds from being public.
export default {
  async fetch(request, env) {
    if (request.method !== "GET" && request.method !== "HEAD") {
      return new Response("", { status: 405, headers: { Allow: "GET, HEAD" } });
    }
    const m = new URL(request.url).pathname.match(/^\/([a-z0-9-]{1,32})\/([A-Za-z0-9_-][A-Za-z0-9._-]{0,63})$/);
    if (!m) return new Response("", { status: 404 });
    const [, channel, file] = m;
    if (!(await allowed(request.headers.get("Authorization") || "", channel, env))) {
      return new Response("", { status: 401 });
    }
    // A fresh request with none of the board's headers, so the file comes back whole and uncompressed.
    const asset = await env.ASSETS.fetch(new URL(`/${channel}/${file}`, request.url).toString());
    if (asset.status !== 200) return new Response("", { status: 404 });
    const body = await asset.arrayBuffer();
    const headers = {
      "Content-Type": file.endsWith(".json") ? "application/json" : file.endsWith(".sig") ? "text/plain" : "application/octet-stream",
      "Cache-Control": "no-store",
      // A fixed length, never chunked: the board reads the bytes straight off the socket.
      "Content-Length": String(body.byteLength),
    };
    const etag = asset.headers.get("ETag");
    if (etag) headers.ETag = etag;
    return new Response(request.method === "HEAD" ? null : body, { headers });
  },
};

async function allowed(auth, channel, env) {
  const token = auth.startsWith("Bearer ") ? auth.slice(7).trim() : "";
  if (!token) return false;
  let tokens;
  try {
    tokens = JSON.parse(env.TOKENS || "{}");
  } catch {
    return false;
  }
  const want = await digest(token);
  let ok = false;
  for (const [t, c] of Object.entries(tokens)) {
    // Every token is compared, the same way, so the time taken says nothing about which matched.
    if (crypto.subtle.timingSafeEqual(want, await digest(t)) && c === channel) ok = true;
  }
  return ok;
}

const digest = (s) => crypto.subtle.digest("SHA-256", new TextEncoder().encode(s));
