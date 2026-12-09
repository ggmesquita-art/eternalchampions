#!/usr/bin/env python3
"""Compile RetroArch .slang shaders to SDL_gpu SPIR-V, DXIL and MSL + C header with reflection."""

import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

PRAGMA_STRIP_RE = re.compile(r"^\s*#\s*pragma\s+(parameter|name|format)\b.*$", re.MULTILINE)
INCLUDE_RE = re.compile(r'^\s*#\s*include\s+"([^"]+)"\s*$', re.MULTILINE)
VERSION_RE = re.compile(r"^\s*#\s*version\s+.*$", re.MULTILINE)
STAGE_RE = re.compile(r"^\s*#\s*pragma\s+stage\s+(vertex|fragment)\b.*$", re.MULTILINE)

UBO_BLOCK_RE = re.compile(
    r"layout\s*\(([^)]*)\)\s*uniform\s+(\w+)\s*\{([^}]*)\}\s*(\w*)\s*;",
    re.DOTALL,
)
SAMPLER_RE = re.compile(
    r"(?:layout\s*\(([^)]*)\)\s*)?uniform\s+sampler2D\s+(\w+)\s*;"
)


def strip_comments(src: str) -> str:
    src = re.sub(r"/\*.*?\*/", "", src, flags=re.DOTALL)
    src = re.sub(r"//[^\n]*", "", src)
    return src


def preprocess_includes(path: Path, seen: set[Path] | None = None) -> str:
    if seen is None:
        seen = set()
    canon = path.resolve()
    if canon in seen:
        return ""
    seen.add(canon)
    text = path.read_text(encoding="utf-8", errors="replace").replace("\r\n", "\n")

    def repl(m: re.Match[str]) -> str:
        inc = path.parent / m.group(1)
        if not inc.exists():
            raise FileNotFoundError(f"Include not found: {inc} (from {path})")
        return preprocess_includes(inc, seen.copy())

    return INCLUDE_RE.sub(repl, text)


def split_stages(src: str) -> tuple[str, str, str]:
    ver_m = VERSION_RE.search(src)
    version_line = ver_m.group(0).strip() if ver_m else "#version 450"
    src_no_ver = VERSION_RE.sub("", src, count=1)
    src_clean = PRAGMA_STRIP_RE.sub("", src_no_ver)

    matches = list(STAGE_RE.finditer(src_clean))
    if not matches:
        raise ValueError("Missing #pragma stage vertex/fragment")

    preamble = src_clean[: matches[0].start()]
    vs_parts: list[str] = []
    fs_parts: list[str] = []
    for idx, m in enumerate(matches):
        start = m.end()
        end = matches[idx + 1].start() if idx + 1 < len(matches) else len(src_clean)
        body = src_clean[start:end]
        if m.group(1) == "vertex":
            vs_parts.append(body)
        else:
            fs_parts.append(body)

    return version_line, preamble, "\n".join(vs_parts), "\n".join(fs_parts)


def ubo_is_used(body_no_comments: str, struct_body: str, inst_name: str) -> bool:
    if inst_name:
        return re.search(rf"\b{re.escape(inst_name)}\b", body_no_comments) is not None
    # Anonymous UBO: check field names
    for line in strip_comments(struct_body).split(";"):
        toks = line.strip().split()
        if toks:
            field = re.sub(r"\[.*$", "", toks[-1])
            if field and re.search(rf"\b{re.escape(field)}\b", body_no_comments):
                return True
    return False


def build_stage_glsl(
    version_line: str,
    preamble: str,
    stage_body: str,
    is_vertex: bool,
    drop_inst_names: set[str] | None = None,
) -> str:
    ubo_set = 1 if is_vertex else 3
    smp_set = 0 if is_vertex else 2
    drop_inst_names = drop_inst_names or set()
    body_nc = strip_comments(stage_body)

    # First collect all UBOs across preamble + stage_body to check usage in stage_body + remaining preamble helpers
    combined = preamble + "\n" + stage_body
    # Helper functions in preamble might reference UBOs too
    preamble_no_ubos = UBO_BLOCK_RE.sub("", preamble)
    usage_haystack = strip_comments(preamble_no_ubos + "\n" + stage_body)

    ubo_idx = 0
    smp_idx = 0

    def rewrite_ubo(m: re.Match[str]) -> str:
        nonlocal ubo_idx
        attrs, sname, sbody, inst = m.group(1), m.group(2), m.group(3), m.group(4)
        key = inst or sname
        if key in drop_inst_names or not ubo_is_used(usage_haystack, sbody, inst):
            return ""
        b = ubo_idx
        ubo_idx += 1
        return f"layout(std140, set = {ubo_set}, binding = {b}) uniform {sname} {{{sbody}}} {inst};"

    def rewrite_sampler(m: re.Match[str]) -> str:
        nonlocal smp_idx
        name = m.group(2)
        b = smp_idx
        smp_idx += 1
        return f"layout(set = {smp_set}, binding = {b}) uniform sampler2D {name};"

    rewritten = UBO_BLOCK_RE.sub(rewrite_ubo, combined)
    rewritten = SAMPLER_RE.sub(rewrite_sampler, rewritten)
    return f"{version_line}\n{rewritten}\n"


def run_cmd(cmd: list[str], label: str) -> str:
    res = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    if res.returncode != 0:
        raise RuntimeError(f"{label} failed ({res.returncode}):\nCMD: {' '.join(cmd)}\nSTDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}")
    return res.stdout


def map_member_kind(tname: str) -> int:
    # 0=float, 1=int, 2=uint, 3=vec2, 4=vec4, 5=mat4
    t = tname.strip()
    if t == "float":
        return 0
    if t == "int":
        return 1
    if t == "uint":
        return 2
    if t == "vec2":
        return 3
    if t == "vec4":
        return 4
    if t == "mat4":
        return 5
    raise ValueError(f"Unsupported UBO member type in .slang reflection: {t!r}")


def parse_reflection(reflect_json: str) -> tuple[list[dict], list[dict]]:
    data = json.loads(reflect_json)
    types = data.get("types", {})
    ubos = []
    for u in data.get("ubos", []):
        tinfo = types.get(u.get("type", ""), {})
        members = []
        for m in tinfo.get("members", []):
            members.append({
                "name": m["name"],
                "offset": int(m.get("offset", 0)),
                "kind": map_member_kind(m["type"]),
            })
        ubos.append({
            "set": int(u.get("set", 0)),
            "binding": int(u.get("binding", 0)),
            "size": int(u.get("block_size", 0)),
            "name": u.get("name", ""),
            "members": members,
        })
    ubos.sort(key=lambda x: x["binding"])

    samplers = []
    for t in data.get("textures", []):
        samplers.append({
            "set": int(t.get("set", 0)),
            "binding": int(t.get("binding", 0)),
            "name": t.get("name", ""),
        })
    samplers.sort(key=lambda x: x["binding"])
    return ubos, samplers


def compile_stage(
    stem: str,
    stage_tag: str,
    glsl_ext: str,
    is_vertex: bool,
    version_line: str,
    preamble: str,
    body: str,
    out_dir: Path,
    glslang: str,
    spirv_cross: str,
    dxc: str | None,
) -> dict:
    drop: set[str] = set()
    spv_path = out_dir / f"{stem}.{stage_tag}.spv"
    glsl_path = out_dir / f"{stem}.{stage_tag}.{glsl_ext}"

    for _attempt in range(4):
        src = build_stage_glsl(version_line, preamble, body, is_vertex, drop)
        glsl_path.write_text(src, encoding="utf-8")
        run_cmd([glslang, "-V", "-S", glsl_ext, "-o", str(spv_path), str(glsl_path)], f"glslang {stem}.{stage_tag}")
        refl_str = run_cmd([spirv_cross, str(spv_path), "--reflect"], f"reflect {stem}.{stage_tag}")
        ubos, samplers = parse_reflection(refl_str)

        expected_bindings = list(range(len(ubos)))
        actual_bindings = [u["binding"] for u in ubos]
        expected_smp = list(range(len(samplers)))
        actual_smp = [s["binding"] for s in samplers]

        if actual_bindings == expected_bindings and actual_smp == expected_smp:
            break

        # Find dead UBOs that were declared but stripped by SPIR-V dead code elimination
        live_names = {u["name"] for u in ubos}
        added = False
        for m in UBO_BLOCK_RE.finditer(preamble + "\n" + body):
            sname, inst = m.group(2), m.group(4)
            key = inst or sname
            if key not in drop and sname not in live_names and inst not in live_names:
                drop.add(key)
                added = True
        if not added:
            raise RuntimeError(
                f"{stem}.{stage_tag}: non-contiguous bindings ubos={actual_bindings} samplers={actual_smp}"
            )
    else:
        raise RuntimeError(f"{stem}.{stage_tag}: failed to compact bindings")

    hlsl_path = out_dir / f"{stem}.{stage_tag}.hlsl"
    dxil_path = out_dir / f"{stem}.{stage_tag}.dxil"
    msl_path = out_dir / f"{stem}.{stage_tag}.metal"

    run_cmd(
        [spirv_cross, str(spv_path), "--hlsl", "--shader-model", "60", "--hlsl-enable-compat", "--output", str(hlsl_path)],
        f"spirv-cross hlsl {stem}.{stage_tag}",
    )
    if dxc:
        profile = "vs_6_0" if is_vertex else "ps_6_0"
        run_cmd([dxc, "-T", profile, "-E", "main", "-O3", "-Fo", str(dxil_path), str(hlsl_path)], f"dxc {stem}.{stage_tag}")
    run_cmd([spirv_cross, str(spv_path), "--msl", "--msl-version", "20100", "--output", str(msl_path)], f"spirv-cross msl {stem}.{stage_tag}")

    return {
        "spv": spv_path.read_bytes(),
        "dxil": dxil_path.read_bytes() if (dxc and dxil_path.exists()) else b"",
        "msl": msl_path.read_bytes(),
        "ubos": ubos,
        "samplers": samplers,
    }


def fmt_c_bytes(sym: str, data: bytes) -> str:
    if not data:
        return f"static const unsigned char {sym}[] = {{ 0 }};\nstatic const size_t {sym}_size = 0;\n"
    hex_bytes = ",".join(f"0x{b:02x}" for b in data)
    return f"static const unsigned char {sym}[] = {{ {hex_bytes} }};\nstatic const size_t {sym}_size = {len(data)};\n"


def c_ident(s: str) -> str:
    return re.sub(r"[^a-zA-Z0-9_]", "_", s)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--glslang", required=True)
    ap.add_argument("--spirv-cross", required=True)
    ap.add_argument("--dxc", default="")
    ap.add_argument("--out-dir", required=True)
    ap.add_argument("--out-header", required=True)
    ap.add_argument("--root", required=True)
    ap.add_argument("shaders", nargs="+")
    args = ap.parse_args()

    out_dir = Path(args.out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    root_dir = Path(args.root).resolve()
    dxc = args.dxc if (args.dxc and Path(args.dxc).exists()) else None

    entries = []
    for sh_arg in args.shaders:
        sh_path = Path(sh_arg).resolve()
        rel = sh_path.relative_to(root_dir).as_posix()
        stem = c_ident(sh_path.stem)
        expanded = preprocess_includes(sh_path)
        ver, pre, vs_body, fs_body = split_stages(expanded)

        vs = compile_stage(stem, "vs", "vert", True, ver, pre, vs_body, out_dir, args.glslang, args.spirv_cross, dxc)
        fs = compile_stage(stem, "fs", "frag", False, ver, pre, fs_body, out_dir, args.glslang, args.spirv_cross, dxc)
        entries.append((sh_path.name, rel, stem, vs, fs))

    parts = [
        "/* Auto-generated by tools/shaders/compile_slang.py — DO NOT EDIT. */\n",
        "#pragma once\n",
        "#include <stddef.h>\n#include <stdint.h>\n\n",
        "typedef struct ScBuiltinUboMember {\n",
        "    const char *name;\n",
        "    uint16_t    offset;\n",
        "    uint8_t     kind; /* 0=float, 1=int, 2=uint, 3=vec2, 4=vec4, 5=mat4 */\n",
        "} ScBuiltinUboMember;\n\n",
        "typedef struct ScBuiltinUbo {\n",
        "    uint8_t                    slot;\n",
        "    uint16_t                   size;\n",
        "    const ScBuiltinUboMember  *members;\n",
        "    uint16_t                   nmembers;\n",
        "} ScBuiltinUbo;\n\n",
        "typedef struct ScBuiltinSampler {\n",
        "    uint8_t     slot;\n",
        "    const char *name;\n",
        "} ScBuiltinSampler;\n\n",
        "typedef struct ScBuiltinShader {\n",
        "    const char *key;\n",
        "    const char *rel;\n",
        "    const unsigned char *vs_dxil; size_t vs_dxil_size;\n",
        "    const unsigned char *vs_spv;  size_t vs_spv_size;\n",
        "    const unsigned char *vs_msl;  size_t vs_msl_size;\n",
        "    const unsigned char *fs_dxil; size_t fs_dxil_size;\n",
        "    const unsigned char *fs_spv;  size_t fs_spv_size;\n",
        "    const unsigned char *fs_msl;  size_t fs_msl_size;\n",
        "    const ScBuiltinUbo     *vs_ubos;     uint8_t vs_num_ubos;\n",
        "    const ScBuiltinUbo     *fs_ubos;     uint8_t fs_num_ubos;\n",
        "    const ScBuiltinSampler *fs_samplers; uint8_t fs_num_samplers;\n",
        "} ScBuiltinShader;\n\n",
    ]

    table_rows = []
    for name, rel, stem, vs, fs in entries:
        for st_name, st in (("vs", vs), ("fs", fs)):
            parts.append(fmt_c_bytes(f"sc_{stem}_{st_name}_dxil", st["dxil"]))
            parts.append(fmt_c_bytes(f"sc_{stem}_{st_name}_spv", st["spv"]))
            parts.append(fmt_c_bytes(f"sc_{stem}_{st_name}_msl", st["msl"]))

            if st["ubos"]:
                ubo_inits = []
                for ui, u in enumerate(st["ubos"]):
                    msym = f"sc_{stem}_{st_name}_ubo{ui}_members"
                    if u["members"]:
                        m_rows = ", ".join(
                            f'{{"{m["name"]}", {m["offset"]}u, {m["kind"]}u}}' for m in u["members"]
                        )
                        parts.append(f"static const ScBuiltinUboMember {msym}[] = {{ {m_rows} }};\n")
                        ubo_inits.append(f'{{{u["binding"]}u, {u["size"]}u, {msym}, {len(u["members"])}u}}')
                    else:
                        ubo_inits.append(f'{{{u["binding"]}u, {u["size"]}u, NULL, 0u}}')
                parts.append(f"static const ScBuiltinUbo sc_{stem}_{st_name}_ubos[] = {{ {', '.join(ubo_inits)} }};\n")

        if fs["samplers"]:
            s_rows = ", ".join(f'{{{s["binding"]}u, "{s["name"]}"}}' for s in fs["samplers"])
            parts.append(f"static const ScBuiltinSampler sc_{stem}_fs_samplers[] = {{ {s_rows} }};\n")

        vs_ubo_ptr = f"sc_{stem}_vs_ubos" if vs["ubos"] else "NULL"
        fs_ubo_ptr = f"sc_{stem}_fs_ubos" if fs["ubos"] else "NULL"
        fs_smp_ptr = f"sc_{stem}_fs_samplers" if fs["samplers"] else "NULL"
        table_rows.append(
            f'    {{"{name}", "{rel}", '
            f'sc_{stem}_vs_dxil, {len(vs["dxil"])}u, '
            f'sc_{stem}_vs_spv, {len(vs["spv"])}u, '
            f'sc_{stem}_vs_msl, {len(vs["msl"])}u, '
            f'sc_{stem}_fs_dxil, {len(fs["dxil"])}u, '
            f'sc_{stem}_fs_spv, {len(fs["spv"])}u, '
            f'sc_{stem}_fs_msl, {len(fs["msl"])}u, '
            f'{vs_ubo_ptr}, {len(vs["ubos"])}u, '
            f'{fs_ubo_ptr}, {len(fs["ubos"])}u, '
            f'{fs_smp_ptr}, {len(fs["samplers"])}u}}'
        )

    parts.append("static const ScBuiltinShader k_sc_builtins[] = {\n")
    parts.append(",\n".join(table_rows))
    parts.append(f"\n}};\nstatic const size_t k_sc_builtin_count = {len(table_rows)}u;\n")

    out_hdr = Path(args.out_header)
    out_hdr.parent.mkdir(parents=True, exist_ok=True)
    new_txt = "".join(parts)
    if not out_hdr.exists() or out_hdr.read_text(encoding="utf-8") != new_txt:
        out_hdr.write_text(new_txt, encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
