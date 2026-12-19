#!/usr/bin/env python3
"""Compile the Vulkan GLSL sources and refresh VulkanShaderData.inc.

Requires glslangValidator in PATH, or set GLSLANG_VALIDATOR to its executable.
The generated header embeds SPIR-V as uint32_t arrays so the normal build does
not need the shader compiler.
"""

from __future__ import annotations

import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]
SHADER_DIR = ROOT / "src" / "SexyAppFramework" / "graphics" / "backends" / "vulkan" / "shaders"
OUTPUT = SHADER_DIR / "VulkanShaderData.inc"

SOURCES = [
    ("pvz_render.vert", "kRenderVert"),
    ("pvz_render.frag", "kRenderFrag"),
]


def find_validator() -> str:
    configured = os.environ.get("GLSLANG_VALIDATOR")
    candidates = [configured, "glslangValidator", "glslang"]
    for candidate in candidates:
        if not candidate:
            continue
        found = shutil.which(candidate)
        if found:
            return found
        path = Path(candidate)
        if path.is_file():
            return str(path)
    raise SystemExit("glslangValidator not found; add it to PATH or set GLSLANG_VALIDATOR")


def main() -> int:
    validator = find_validator()
    lines = [
        "/* Generated from pvz_render.vert / pvz_render.frag with glslangValidator -V --target-env vulkan1.0. Do not edit by hand. */\n",
        "#pragma once\n#include <cstdint>\n\nnamespace Sexy::VulkanShaderData\n{\n",
    ]
    with tempfile.TemporaryDirectory(prefix="pvz-vulkan-shaders-") as temp_dir:
        for source_name, symbol in SOURCES:
            source_path = SHADER_DIR / source_name
            output_path = Path(temp_dir) / (source_name + ".spv")
            command = [
                validator,
                "-V",
                "--target-env",
                "vulkan1.0",
                "-o",
                str(output_path),
                str(source_path),
            ]
            result = subprocess.run(command)
            if result.returncode != 0:
                print(f"Shader compilation failed for {source_name}", file=sys.stderr)
                return result.returncode
            data = output_path.read_bytes()
            if len(data) % 4 != 0:
                raise SystemExit(f"SPIR-V size for {source_name} is not a multiple of four")
            words = struct.unpack(f"<{len(data) // 4}I", data)
            lines.append(f"inline constexpr uint32_t {symbol}[] = {{\n")
            for index in range(0, len(words), 8):
                chunk = ", ".join(f"0x{word:08x}u" for word in words[index:index + 8])
                lines.append(f"    {chunk},\n")
            lines.append("};\n")
            lines.append(f"inline constexpr uint32_t {symbol}Size = {len(data)}u;\n\n")
    lines.append("}\n")
    OUTPUT.write_text("".join(lines), encoding="utf-8", newline="\n")
    print(f"Wrote {OUTPUT.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
