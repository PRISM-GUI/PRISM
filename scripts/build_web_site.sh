#!/bin/bash
# Assemble the GitHub Pages site from an emscripten build of the examples.
# Usage: scripts/build_web_site.sh [wasm-builddir] [outdir]
# An emscripten build also has the browser peer (crdt is on by default). crdt_twins, crdt_markdown
# and crdt_rich ship whenever they were built: both their replicas live on the page, so they need
# nothing else. crdt_pair is a page that joins a hub, so it is published only with PRISM_WEB_CRDT=1,
# next to a desktop `crdt_hub` to talk to.
set -euo pipefail

builddir="${1:-builddir-wasm}"
outdir="${2:-_site}"
# page:screenshot (the system monitor's capture keeps its README name)
examples=(widget_gallery:widget_gallery model_notes:model_notes model_system_monitor:system_monitor perf_lab:perf_lab model_lab_bench:lab_bench model_synth_rack:synth_rack model_data_studio:data_studio model_task_runner:task_runner sdr_waterfall:sdr_waterfall)
crdt_cards=''
if [ "${PRISM_WEB_CRDT:-0}" = 1 ]; then
    examples+=(crdt_pair:)
    crdt_cards+='<a class="card" href="crdt_pair.html"><div><h2>Browser peer</h2><span>One window whose model is a crdt::Doc synced over a WebSocket. Start the desktop crdt_hub (it serves ./web), open this page from that hub, and edit either side.</span></div></a>'
fi
if [ -f "$builddir/examples/crdt_twins/crdt_twins.html" ]; then
    examples+=(crdt_twins:)
    crdt_cards+='<a class="card" href="crdt_twins.html"><div><h2>Mixer twins</h2><span>Two mixers side by side, each its own CRDT document, kept in step by the y-protocols sync. Drag one, the other follows.</span></div></a>'
fi
if [ -f "$builddir/examples/crdt_markdown/crdt_markdown.html" ]; then
    examples+=(crdt_markdown:)
    crdt_cards+='<a class="card" href="crdt_markdown.html"><div><h2>Markdown twins</h2><span>One Markdown source, two peers on the page, kept in step by the y-protocols sync. Type on one side and the other follows, each rendering its own preview.</span></div></a>'
fi
if [ -f "$builddir/examples/crdt_rich/crdt_rich.html" ]; then
    examples+=(crdt_rich:)
    crdt_cards+='<a class="card" href="crdt_rich.html"><div><h2>Rich text twins</h2><span>One rich text, two peers on the page. Bold a word on one side and the other shows it bold: the characters and their formatting merge together.</span></div></a>'
fi
if [ -f "$builddir/examples/crdt_review/crdt_review.html" ]; then
    examples+=(crdt_review:)
    crdt_cards+='<a class="card" href="crdt_review.html"><div><h2>Reviewing an agent</h2><span>An agent edits a fork of your text, and the review shows what it changed: added words green, removed words struck through. Accept each change, or all of them, and the original takes them as your own edits.</span></div></a>'
fi

coi_version=0.1.7
coi_sha256=03d2f35be3249f5eeb4e214c5daf2be8067e2b24630aaef26a1247b723f2d05d

rm -rf "$outdir"
mkdir -p "$outdir/screenshots"
cp examples/web/index.html "$outdir/"
sed -i "s|<!-- crdt:card -->|${crdt_cards}|" "$outdir/index.html"

curl -sfL "https://cdn.jsdelivr.net/npm/coi-serviceworker@${coi_version}/coi-serviceworker.min.js" \
    -o "$outdir/coi-serviceworker.js"
echo "${coi_sha256}  $outdir/coi-serviceworker.js" | sha256sum -c --quiet

for entry in "${examples[@]}"; do
    name="${entry%%:*}" shot="${entry##*:}"
    cp "$builddir/examples/$name/$name".{html,js,wasm,data} "$outdir/"
    if [ -n "$shot" ]; then
        cp "doc/screenshots/$shot.svg" "$outdir/screenshots/"
    fi
done

# prism-trace's page: reads a board's profile dump over Web Serial, hands it to Perfetto.
cp tools/prism-trace/web/trace.html "$outdir/"
cp "$builddir/tools/prism-trace/web/prism-trace-web".{js,wasm} "$outdir/"

echo "Site assembled in $outdir/"
