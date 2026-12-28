#!/usr/bin/env python3
"""Fetch the CC0 showcase assets from Poly Haven and pack models as GLB.

Everything downloaded here is CC0 (Poly Haven). The script:
  * downloads the selected HDRI (.hdr) files into assets/showcase/hdri/
  * downloads the selected PBR texture maps (diffuse / nor_gl / arm) into
    assets/showcase/textures/<id>/
  * downloads Poly Haven glTF model bundles (gltf + bin + textures), packs them
    into self-contained .glb files in assets/showcase/models/
  * writes assets/showcase/ASSETS.md with source URLs, authors, licenses and
    file sizes.

Temporary downloads go to a cache directory outside the repository (default
/tmp/o5m-showcase-cache) so the workspace only ever holds the final assets.

Usage:
    python3 showcase/scripts/fetch_assets.py [--cache-dir DIR] [--only NAME]
"""
import argparse
import concurrent.futures
import json
import os
import struct
import subprocess
import sys
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
OUT = os.path.join(ROOT, "assets", "showcase")
API = "https://api.polyhaven.com"

# --- asset manifest --------------------------------------------------------
HDRIS = [
    # id, resolution
    ("qwantani_sunset_puresky", "4k"),
    ("qwantani_night_puresky", "2k"),
    ("brown_photostudio_02", "2k"),
]

TEXTURES = [
    # id, resolution, maps needed
    ("precast_stone_paving", "2k", ["Diffuse", "nor_gl", "arm"]),
    ("patterned_paving", "2k", ["Diffuse", "nor_gl", "arm"]),
    ("plastered_wall_02", "2k", ["Diffuse", "nor_gl", "arm"]),
    ("plastered_wall", "2k", ["Diffuse", "nor_gl", "arm"]),
    ("castle_brick_02_red", "2k", ["Diffuse", "nor_gl", "arm"]),
    ("marble_01", "2k", ["Diffuse", "nor_gl", "arm"]),
    ("stone_wall_04", "1k", ["Diffuse", "nor_gl", "arm"]),
    ("oak_wood_planks", "1k", ["Diffuse", "nor_gl", "arm"]),
    ("brown_planks_03", "1k", ["Diffuse", "nor_gl", "arm"]),
]

MODELS = [
    # id, gltf texture resolution
    ("wooden_crate_01", "1k"),
    ("wooden_crate_02", "1k"),
    ("Barrel_01", "1k"),
    ("wine_barrel_01", "1k"),
    ("WoodenTable_01", "1k"),
    ("WoodenTable_02", "1k"),
    ("painted_wooden_bench", "1k"),
    ("wooden_stool_01", "1k"),
    ("planter_box_01", "1k"),
    ("planter_box_02", "1k"),
    ("potted_plant_04", "1k"),
    ("wicker_basket_01", "1k"),
    ("ceramic_vase_01", "1k"),
    ("ceramic_vase_02", "1k"),
    ("ceramic_vase_03", "1k"),
    ("ceramic_vase_04", "1k"),
    ("antique_ceramic_vase_01", "1k"),
    ("brass_vase_01", "1k"),
    ("brass_vase_02", "1k"),
    ("brass_vase_03", "1k"),
    ("brass_vase_04", "1k"),
    ("brass_pot_01", "1k"),
    ("brass_pot_02", "1k"),
    ("wooden_lantern_01", "1k"),
    ("lantern_chandelier_01", "1k"),
    ("street_lamp_01", "1k"),
    ("gothic_statue", "2k"),
    ("marble_bust_01", "2k"),
    ("Chandelier_01", "2k"),
    ("Chandelier_02", "1k"),
    ("GothicCabinet_01", "1k"),
    ("ArmChair_01", "1k"),
    ("fancy_picture_frame_01", "1k"),
    ("vintage_oil_lamp", "1k"),
    ("hanging_industrial_lamp", "1k"),
    ("horse_statue_01", "1k"),
]


def curl(url, dest=None, retries=4, timeout=180):
    """Fetch URL through curl (the sandbox proxy rejects urllib's UA)."""
    for attempt in range(retries):
        args = ["curl", "-sL", "--fail", "-m", str(timeout)]
        if dest is not None:
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            if os.path.exists(dest) and os.path.getsize(dest) > 0:
                return dest
            args += ["-o", dest, url]
            res = subprocess.run(args, capture_output=True)
            if res.returncode == 0 and os.path.exists(dest) and os.path.getsize(dest) > 0:
                return dest
        else:
            res = subprocess.run(args + [url], capture_output=True)
            if res.returncode == 0:
                return res.stdout
        time.sleep(1.5 * (attempt + 1))
    raise RuntimeError(f"download failed: {url}")


def get_json(path):
    return json.loads(curl(f"{API}/{path}"))


def load_asset_meta(kind):
    return get_json(f"assets?t={kind}")


def download_hdri(cache, asset_id, res, meta):
    files = get_json(f"files/{asset_id}")
    url = files["hdri"][res]["hdr"]["url"]
    name = f"{asset_id}_{res}.hdr"
    dest = os.path.join(OUT, "hdri", name)
    print(f"[hdri] {asset_id} {res} -> {name}", flush=True)
    curl(url, os.path.join(cache, "hdri", name))
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    if not os.path.exists(dest) or os.path.getsize(dest) != os.path.getsize(os.path.join(cache, "hdri", name)):
        with open(os.path.join(cache, "hdri", name), "rb") as src, open(dest, "wb") as dst:
            dst.write(src.read())
    return {
        "kind": "HDRI",
        "id": asset_id,
        "res": res,
        "title": meta.get("name", asset_id),
        "authors": meta.get("authors", {}),
        "url": f"https://polyhaven.com/a/{asset_id}",
        "file": f"hdri/{name}",
        "bytes": os.path.getsize(dest),
        "extra": f"{res} Radiance HDR, CC0",
    }


def download_texture(cache, asset_id, res, maps, meta):
    files = get_json(f"files/{asset_id}")
    out_dir = os.path.join(OUT, "textures", asset_id)
    os.makedirs(out_dir, exist_ok=True)
    entries = []
    for map_name in maps:
        opts = files[map_name][res]
        fmt = "jpg" if "jpg" in opts else ("png" if "png" in opts else sorted(opts)[0])
        url = opts[fmt]["url"]
        suffix = {"Diffuse": "diff", "nor_gl": "nor_gl", "arm": "arm"}[map_name]
        name = f"{asset_id}_{res}_{suffix}.{fmt}"
        cached = os.path.join(cache, "textures", name)
        print(f"[tex] {asset_id} {res} {map_name} -> {name}", flush=True)
        curl(url, cached)
        dest = os.path.join(out_dir, name)
        with open(cached, "rb") as src, open(dest, "wb") as dst:
            dst.write(src.read())
        entries.append({"file": f"textures/{asset_id}/{name}", "bytes": os.path.getsize(dest),
                        "map": map_name})
    return {
        "kind": "Texture",
        "id": asset_id,
        "res": res,
        "title": meta.get("name", asset_id),
        "authors": meta.get("authors", {}),
        "url": f"https://polyhaven.com/a/{asset_id}",
        "files": entries,
        "extra": f"{res} maps: diffuse (sRGB), nor_gl (OpenGL normal), arm (AO/Rough/Metal), CC0",
    }


def download_model(cache, asset_id, res, meta):
    files = get_json(f"files/{asset_id}")
    g = files["gltf"][res]["gltf"]
    base_url = g["url"].rsplit("/", 1)[0]
    raw_dir = os.path.join(cache, "models", f"{asset_id}_{res}")
    os.makedirs(raw_dir, exist_ok=True)

    gltf_local = os.path.join(raw_dir, f"{asset_id}.gltf")
    curl(g["url"], gltf_local)
    with open(gltf_local, "r", encoding="utf-8") as f:
        doc = json.load(f)

    # Download every external resource (buffers and images).
    includes = g.get("include", {})
    def fetch_include(rel):
        dest = os.path.join(raw_dir, rel)
        entry = includes.get(rel, {})
        url = entry.get("url") or (base_url + "/" + rel)
        curl(url, dest)
        return rel
    rels = set(includes.keys())
    for buf in doc.get("buffers", []):
        if "uri" in buf and not buf["uri"].startswith("data:"):
            rels.add(buf["uri"])
    for img in doc.get("images", []):
        if "uri" in img and not img["uri"].startswith("data:"):
            rels.add(img["uri"])
    with concurrent.futures.ThreadPoolExecutor(max_workers=6) as ex:
        list(ex.map(fetch_include, sorted(rels)))

    # Pack into a GLB: one binary chunk holding all buffers then all images.
    for buf in doc.get("buffers", []):
        if "uri" in buf and buf["uri"].startswith("data:"):
            raise RuntimeError(f"{asset_id}: data-URI buffer not supported by packer")
    blobs = []
    buf_bases = []
    offset = 0
    for buf in doc.get("buffers", []):
        data = open(os.path.join(raw_dir, buf["uri"]), "rb").read()
        buf_bases.append(offset)
        blobs.append(data)
        offset = (offset + len(data) + 3) & ~3
        blobs.append(b"\x00" * (offset - (buf_bases[-1] + len(data))))
    for view in doc.get("bufferViews", []):
        b = view.get("buffer", 0)
        view["byteOffset"] = view.get("byteOffset", 0) + buf_bases[b]
        view["buffer"] = 0
    for img in doc.get("images", []):
        uri = img.pop("uri", None)
        if uri is None:
            continue
        data = open(os.path.join(raw_dir, uri), "rb").read()
        img["mimeType"] = "image/png" if uri.lower().endswith(".png") else "image/jpeg"
        start = offset
        padded_len = (len(data) + 3) & ~3
        doc.setdefault("bufferViews", []).append({
            "buffer": 0, "byteOffset": start, "byteLength": len(data)})
        img["bufferView"] = len(doc["bufferViews"]) - 1
        blobs.append(data)
        blobs.append(b"\x00" * (padded_len - len(data)))
        offset = start + padded_len
    doc["buffers"] = [{"byteLength": offset}]
    # Keep only core extensions that the engine ignores safely; tinygltf
    # still parses materials when unknown extensions are absent from data.
    json_bytes = json.dumps(doc, separators=(",", ":")).encode("utf-8")
    while len(json_bytes) % 4 != 0:
        json_bytes += b" "
    bin_bytes = b"".join(blobs)
    total = 12 + 8 + len(json_bytes) + 8 + len(bin_bytes)
    glb = bytearray()
    glb += struct.pack("<III", 0x46546C67, 2, total)
    glb += struct.pack("<II", len(json_bytes), 0x4E4F534A) + json_bytes
    glb += struct.pack("<II", len(bin_bytes), 0x004E4942) + bin_bytes
    dest = os.path.join(OUT, "models", f"{asset_id}.glb")
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    with open(dest, "wb") as f:
        f.write(glb)
    print(f"[model] {asset_id} {res} -> models/{asset_id}.glb ({len(glb)//1024} KB)", flush=True)
    return {
        "kind": "Model",
        "id": asset_id,
        "res": res,
        "title": meta.get("name", asset_id),
        "authors": meta.get("authors", {}),
        "url": f"https://polyhaven.com/a/{asset_id}",
        "file": f"models/{asset_id}.glb",
        "bytes": len(glb),
        "polycount": meta.get("polycount", 0),
        "extra": f"glTF bundle {res} packed to GLB, CC0",
    }


def write_manifest(hdris, textures, models):
    lines = []
    lines.append("# Showcase asset manifest\n")
    lines.append("All assets in this directory were downloaded from [Poly Haven](https://polyhaven.com) ")
    lines.append("on 2026-12-27 and are licensed **CC0 1.0 Universal** ")
    lines.append("(public domain dedication, https://creativecommons.org/publicdomain/zero/1.0/). ")
    lines.append("No login or paywall was bypassed; all files came from public Poly Haven download URLs.\n")
    lines.append("Total size: see the tables below. Raw downloads / zip archives are not kept in the repo.\n")

    def authors(entry):
        return ", ".join(entry.get("authors", {}).keys()) or "Poly Haven"

    lines.append("## HDRIs (environment / IBL)\n")
    lines.append("| File | Asset | Author(s) | Source | License | Size |")
    lines.append("|---|---|---|---|---|---|")
    for e in hdris:
        lines.append(f"| `{e['file']}` | {e['title']} ({e['res']}) | {authors(e)} | "
                     f"{e['url']} | CC0 1.0 | {e['bytes']/1e6:.1f} MB |")

    lines.append("\n## PBR textures (procedural architecture / ground)\n")
    lines.append("Each folder holds `diff` (base color, sRGB), `nor_gl` (OpenGL tangent-space normal) ")
    lines.append("and `arm` (R = ambient occlusion, G = roughness, B = metallic).\n")
    lines.append("| Folder | Asset | Author(s) | Source | License | Size |")
    lines.append("|---|---|---|---|---|---|")
    for e in textures:
        total = sum(f["bytes"] for f in e["files"])
        lines.append(f"| `textures/{e['id']}/` | {e['title']} ({e['res']}) | {authors(e)} | "
                     f"{e['url']} | CC0 1.0 | {total/1e6:.1f} MB |")

    lines.append("\n## glTF models (packed to GLB)\n")
    lines.append("| File | Asset | Author(s) | Source | License | Polycount | Size |")
    lines.append("|---|---|---|---|---|---|---|")
    for e in models:
        lines.append(f"| `{e['file']}` | {e['title']} ({e['res']} textures) | {authors(e)} | "
                     f"{e['url']} | CC0 1.0 | {e.get('polycount', 0):,} | {e['bytes']/1e6:.1f} MB |")

    total_bytes = sum(e["bytes"] for e in hdris)
    total_bytes += sum(f["bytes"] for e in textures for f in e["files"])
    total_bytes += sum(e["bytes"] for e in models)
    lines.append(f"\n**Total: {total_bytes/1e6:.1f} MB** "
                 f"({len(hdris)} HDRIs, {len(textures)} texture sets, {len(models)} models).\n")
    lines.append("## Compliance notes\n")
    lines.append("- Every asset used by `o5m_showcase` is listed above and is CC0; no attribution is ")
    lines.append("  legally required, the list is kept for provenance.")
    lines.append("- The repository's existing `assets/models/DamagedHelmet.glb` is CC BY-NC and is **not** ")
    lines.append("  used by the showcase scenes or renders.")
    lines.append("- Poly Haven authors listed per asset as returned by `https://api.polyhaven.com/assets`.")
    with open(os.path.join(OUT, "ASSETS.md"), "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cache-dir", default="/tmp/o5m-showcase-cache")
    ap.add_argument("--only", default="", help="only fetch entries containing this substring")
    args = ap.parse_args()
    cache = args.cache_dir
    os.makedirs(OUT, exist_ok=True)

    hdri_meta = load_asset_meta("hdris")
    tex_meta = load_asset_meta("textures")
    model_meta = load_asset_meta("models")

    def want(name):
        return not args.only or args.only.lower() in name.lower()

    hdri_entries, tex_entries, model_entries = [], [], []
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as ex:
        futs = []
        for aid, res in HDRIS:
            if want(aid):
                futs.append(("hdri", ex.submit(download_hdri, cache, aid, res, hdri_meta[aid])))
        for aid, res, maps in TEXTURES:
            if want(aid):
                futs.append(("tex", ex.submit(download_texture, cache, aid, res, maps, tex_meta[aid])))
        for aid, res in MODELS:
            if want(aid):
                futs.append(("model", ex.submit(download_model, cache, aid, res, model_meta[aid])))
        for kind, fut in futs:
            try:
                entry = fut.result()
            except Exception as exc:  # keep going, report at the end
                print(f"[FAIL] {kind}: {exc}", file=sys.stderr, flush=True)
                raise
            {"hdri": hdri_entries, "tex": tex_entries, "model": model_entries}[kind].append(entry)

    if not args.only:
        hdri_entries.sort(key=lambda e: e["id"])
        tex_entries.sort(key=lambda e: e["id"])
        model_entries.sort(key=lambda e: e["id"])
        write_manifest(hdri_entries, tex_entries, model_entries)
        print("[ok] wrote assets/showcase/ASSETS.md")


if __name__ == "__main__":
    main()
