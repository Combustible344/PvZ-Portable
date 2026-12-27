#!/usr/bin/env python3
"""Generate the Lua reflection metadata for PvZ-Portable.

This is a development-time generator, not a build dependency. The generated
files are committed under src/Plugin and are compiled by the normal build.

Requirements:
    pip install libclang
    a C++20 compiler with its standard headers available

Example (MSYS2 UCRT64 on Windows):
    set PATH=D:\\Runtime\\msys64\\ucrt64\\bin;%PATH%
    python tools/gen_lua_reflection.py --cxx D:\\Runtime\\msys64\\ucrt64\\bin\\c++.exe

The generator parses the game headers with libclang's AST. It exposes public
non-static data members and public non-static methods with simple ABI types.
Private/protected members, constructors/destructors, operators, templates and
methods that take/return complex C++-only types are intentionally skipped.
"""

from __future__ import annotations

import argparse
import collections
import json
import os
import pathlib
import re
import subprocess
import sys

try:
    import clang.cindex as ci
except ImportError:
    print("libclang Python bindings are required: python -m pip install libclang", file=sys.stderr)
    raise

ROOT = pathlib.Path(__file__).resolve().parents[1]
SRC = ROOT / "src"
OUT_HEADERS = SRC / "Plugin" / "PvzpLuaReflectionHeaders.inc"
OUT_TYPES = SRC / "Plugin" / "PvzpLuaReflectionTypes.inc"
OUT_DATA = SRC / "Plugin" / "PvzpLuaReflectionData.inc"

SELECTED_PREFIXES = (
    str(SRC / "Lawn") + os.sep,
    str(SRC / "LawnApp.h"),
    str(SRC / "SexyAppFramework" / "widget") + os.sep,
    str(SRC / "SexyAppFramework" / "misc") + os.sep,
    str(SRC / "SexyAppFramework" / "graphics") + os.sep,
    str(SRC / "SexyAppFramework" / "SexyApp.h"),
    str(SRC / "SexyAppFramework" / "SexyAppBase.h"),
)


def norm(text: str) -> str:
    return re.sub(r"\s+", " ", text.strip())


def c_string(text: str) -> str:
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n").replace("\r", "\\r") + '"'


def path_key(text: str) -> str:
    return str(pathlib.Path(text).resolve()).replace("\\", "/")


SELECTED_PREFIXES = tuple(path_key(p) for p in SELECTED_PREFIXES)

# Declared public in a header but not defined in any linked translation unit.
# Calling these would create an unresolved symbol, so the generator omits them.
SKIP_UNDEFINED_METHODS = {
    ("TitleScreen", "SetRegistered"),
    ("ZenGarden", "CanUseGameObject"),
    ("Sexy::XMLParser", "EndOfFile"),
}

# TRect/TPoint are templates instantiated through typedefs (Sexy::Rect,
# Sexy::Point, ...), so libclang does not give them a normal class definition
# cursor. Their public fields are stable and tiny; add them as explicit
# metadata-only classes so common fields with these value types stay usable.
SUPPLEMENTAL_CLASSES = {
    "Sexy::Rect": [("mX", "int32_t"), ("mY", "int32_t"), ("mWidth", "int32_t"), ("mHeight", "int32_t")],
    "Sexy::FRect": [("mX", "double"), ("mY", "double"), ("mWidth", "double"), ("mHeight", "double")],
    "Sexy::Point": [("mX", "int"), ("mY", "int")],
    "Sexy::FPoint": [("mX", "double"), ("mY", "double")],
}


def selected_file(cursor) -> bool:
    f = cursor.location.file
    if f is None:
        return False
    return path_key(f.name).startswith(SELECTED_PREFIXES)


def qualified_name(cursor) -> str:
    parts = []
    current = cursor
    while current is not None and current.kind != ci.CursorKind.TRANSLATION_UNIT:
        if current.spelling:
            parts.append(current.spelling)
        parent = current.semantic_parent
        if parent is None or parent == current:
            break
        current = parent
    return "::".join(reversed(parts))


def get_cxx_args(cxx: str, umbrella: pathlib.Path) -> list[str]:
    env = os.environ.copy()
    cxx_dir = str(pathlib.Path(cxx).resolve().parent)
    env["PATH"] = cxx_dir + os.pathsep + env.get("PATH", "")
    probe = subprocess.run(
        [cxx, "-std=c++20", "-E", "-x", "c++", "-v", "-"],
        input=b"", stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env, timeout=60,
    )
    output = probe.stdout.decode("utf-8", "replace")
    include_dirs = []
    active = False
    for line in output.splitlines():
        if line.startswith("#include <...> search starts here:"):
            active = True
            continue
        if line.startswith("End of search list."):
            active = False
            continue
        if active:
            include_dirs.append(line.strip())
    if not include_dirs:
        print("could not discover standard include directories from the C++ compiler", file=sys.stderr)
        print(output, file=sys.stderr)
        raise SystemExit(1)

    target = subprocess.run([cxx, "-dumpmachine"], capture_output=True, text=True, env=env).stdout.strip()
    args = [
        "-x", "c++", "-std=c++20",
        "-I" + str(SRC), "-I" + str(SRC / "SexyAppFramework"),
        "-I" + str(ROOT / "third_party" / "imgui"),
        "-I" + str(ROOT / "third_party" / "lua" / "src"),
        "-I" + str(ROOT / "third_party" / "curl" / "include"),
        "-D__builtin_popcountg(x)=__builtin_popcountll(x)",
    ]
    if "mingw" in target:
        args.append("--target=x86_64-w64-windows-gnu")
    for d in include_dirs:
        args.append("-isystem")
        args.append(d)
    # libclang only needs the AST; the umbrella file is supplied by parse().
    args.append("-fsyntax-only")
    return args


def write_umbrella() -> pathlib.Path:
    lines = [
        "// Generated by tools/gen_lua_reflection.py for libclang parsing only.",
        '#include "SexyApp.h"',
        '#include "SexyAppBase.h"',
        '#include "LawnApp.h"',
    ]
    umbrella = ROOT / "build" / "lua_reflection_umbrella.cpp"
    umbrella.parent.mkdir(parents=True, exist_ok=True)
    for path in sorted((SRC / "Lawn").rglob("*.h")):
        rel = path.relative_to(SRC).as_posix()
        lines.append(f'#include "{rel}"')
    for rel in (
        "SexyAppFramework/graphics/Color.h",
        "SexyAppFramework/graphics/Font.h",
        "SexyAppFramework/graphics/Image.h",
    ):
        lines.append(f'#include "{rel}"')
    umbrella.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return umbrella


INT_KINDS = {
    kind for kind in (
        ci.TypeKind.CHAR_S, ci.TypeKind.CHAR_U, ci.TypeKind.SCHAR, ci.TypeKind.UCHAR,
        ci.TypeKind.SHORT, ci.TypeKind.USHORT, ci.TypeKind.INT, ci.TypeKind.UINT,
        ci.TypeKind.LONG, ci.TypeKind.ULONG, ci.TypeKind.LONGLONG, ci.TypeKind.ULONGLONG,
        ci.TypeKind.INT128, ci.TypeKind.UINT128,
        getattr(ci.TypeKind, "WCHAR", ci.TypeKind.INT), getattr(ci.TypeKind, "CHAR16", ci.TypeKind.INT),
        getattr(ci.TypeKind, "CHAR32", ci.TypeKind.INT),
    )
}
FLOAT_KINDS = {ci.TypeKind.FLOAT, ci.TypeKind.DOUBLE, ci.TypeKind.LONGDOUBLE}
CHAR_KINDS = {ci.TypeKind.CHAR_S, ci.TypeKind.CHAR_U, ci.TypeKind.SCHAR, ci.TypeKind.UCHAR}


def strip_ref_cv(type_spelling: str) -> str:
    s = norm(type_spelling)
    s = s.replace("&", " ")
    s = re.sub(r"\b(const|volatile|mutable)\b", " ", s)
    return norm(s)


def is_std_string(t) -> bool:
    s = norm(t.get_canonical().spelling)
    return "basic_string<char" in s and "basic_string_view" not in s


def is_std_string_view(t) -> bool:
    s = norm(t.get_canonical().spelling)
    return "basic_string_view<char" in s


def is_plain_char_pointee(t) -> bool:
    p = t.get_canonical().get_pointee()
    return p.get_canonical().kind in CHAR_KINDS and strip_ref_cv(p.spelling) == "char"


def enum_cpp_name(t) -> str:
    c = t.get_canonical()
    declaration = c.get_declaration()
    name = qualified_name(declaration) if declaration is not None else ""
    return name if name else strip_ref_cv(t.spelling)


class Generator:
    def __init__(self, tu):
        self.tu = tu
        self.classes_by_usr = {}
        self.class_by_id = []
        self.records = {}
        self.skipped_methods = collections.Counter()
        self.unsupported_fields = collections.Counter()
        self.unsupported_returns = collections.Counter()
        self.deleted_skipped = 0
        self.duplicate_overloads = 0
        self._collect_classes()
        self._classify_members()

    # ---------- collection ----------
    def _collect_classes(self):
        def visit(cursor):
            try:
                kind = cursor.kind
            except ValueError:
                kind = None
            if kind in (ci.CursorKind.CLASS_DECL, ci.CursorKind.STRUCT_DECL, ci.CursorKind.UNION_DECL):
                if cursor.is_definition() and selected_file(cursor) and cursor.spelling:
                    p = qualified_name(cursor)
                    if p and not any(x in p for x in ("(anonymous", "anonymous namespace")):
                        self.classes_by_usr.setdefault(cursor.get_usr(), cursor)
            for child in cursor.get_children():
                visit(child)

        visit(self.tu.cursor)

        infos = []
        for cursor in self.classes_by_usr.values():
            infos.append({
                "cursor": cursor,
                "usr": cursor.get_usr(),
                "name": qualified_name(cursor),
            })
        existing_names = {info["name"] for info in infos}
        for name, fields in SUPPLEMENTAL_CLASSES.items():
            if name not in existing_names:
                infos.append({
                    "cursor": None,
                    "usr": None,
                    "name": name,
                    "supplemental_fields": fields,
                })
        infos.sort(key=lambda x: x["name"])
        for index, info in enumerate(infos):
            info["id"] = index
            self.records[info["usr"]] = info
            self.class_by_id.append(info)

    def base_infos(self, info):
        result = []
        for child in info["cursor"].get_children():
            try:
                kind = child.kind
            except ValueError:
                continue
            if kind != ci.CursorKind.CXX_BASE_SPECIFIER:
                continue
            if child.access_specifier != ci.AccessSpecifier.PUBLIC:
                continue
            tokens = [t.spelling for t in child.get_tokens()]
            if "virtual" in tokens:
                self.skipped_methods["virtual base"] += 1
                continue
            definition = child.get_definition()
            if definition is None or definition.get_usr() not in self.records:
                continue
            result.append(self.records[definition.get_usr()])
        return result

    def _record_for_type(self, t):
        return self.records.get(t.get_canonical().get_declaration().get_usr())

    # ---------- type classification ----------
    def classify_param(self, t):
        """Return a simple parameter descriptor or None if unsupported."""
        c = t.get_canonical()
        kind = c.kind
        original = norm(t.spelling)
        if kind == ci.TypeKind.BOOL:
            return {"kind": "bool", "cpp": "bool"}
        if kind == ci.TypeKind.ENUM:
            return {"kind": "enum", "cpp": enum_cpp_name(t)}
        if kind in INT_KINDS:
            return {"kind": "int", "cpp": strip_ref_cv(original)}
        if kind in FLOAT_KINDS:
            return {"kind": "number", "cpp": strip_ref_cv(original)}
        if kind == ci.TypeKind.POINTER:
            pointee = c.get_pointee()
            pkind = pointee.get_canonical().kind
            if is_plain_char_pointee(t) and pointee.is_const_qualified():
                return {"kind": "cstring"}
            if pkind == ci.TypeKind.RECORD:
                rec = self._record_for_type(pointee)
                if rec is not None:
                    return {"kind": "objptr", "class_id": rec["id"], "cls": rec["name"]}
            return None
        if kind == ci.TypeKind.LVALUEREFERENCE:
            pointee = c.get_pointee()
            pkind = pointee.get_canonical().kind
            if pkind == ci.TypeKind.RECORD:
                rec = self._record_for_type(pointee)
                if rec is not None:
                    return {"kind": "objref", "class_id": rec["id"], "cls": rec["name"]}
            if is_std_string(pointee):
                return {"kind": "string"} if pointee.is_const_qualified() else None
            if is_std_string_view(pointee):
                return {"kind": "string_view"} if pointee.is_const_qualified() else None
            if pointee.is_const_qualified():
                if pkind == ci.TypeKind.BOOL:
                    return {"kind": "bool", "cpp": "bool"}
                if pkind == ci.TypeKind.ENUM:
                    return {"kind": "enum", "cpp": enum_cpp_name(pointee)}
                if pkind in INT_KINDS:
                    return {"kind": "int", "cpp": strip_ref_cv(pointee.spelling)}
                if pkind in FLOAT_KINDS:
                    return {"kind": "number", "cpp": strip_ref_cv(pointee.spelling)}
            return None
        if kind in (ci.TypeKind.RVALUEREFERENCE,):
            return None
        if is_std_string(c):
            return {"kind": "string"}
        if is_std_string_view(c):
            return {"kind": "string_view"}
        return None

    def classify_return(self, t):
        c = t.get_canonical()
        kind = c.kind
        original = norm(t.spelling)
        if kind == ci.TypeKind.VOID:
            return {"kind": "void"}
        if kind == ci.TypeKind.BOOL:
            return {"kind": "bool"}
        if kind == ci.TypeKind.ENUM:
            return {"kind": "enum", "cpp": enum_cpp_name(t)}
        if kind in INT_KINDS:
            return {"kind": "int"}
        if kind in FLOAT_KINDS:
            return {"kind": "number"}
        if kind in CHAR_KINDS:
            return {"kind": "int"}
        if kind == ci.TypeKind.POINTER:
            pointee = c.get_pointee()
            pkind = pointee.get_canonical().kind
            if is_plain_char_pointee(t):
                return {"kind": "cstring"}
            if pkind == ci.TypeKind.RECORD:
                rec = self._record_for_type(pointee)
                if rec is not None:
                    return {"kind": "objptr", "class_id": rec["id"], "cls": rec["name"]}
            return None
        if kind == ci.TypeKind.LVALUEREFERENCE:
            pointee = c.get_pointee()
            pkind = pointee.get_canonical().kind
            if pkind == ci.TypeKind.RECORD:
                rec = self._record_for_type(pointee)
                if rec is not None:
                    return {"kind": "objref", "class_id": rec["id"], "cls": rec["name"]}
            if is_std_string(pointee):
                return {"kind": "string"}
            if is_std_string_view(pointee):
                return {"kind": "string_view"}
            if pkind == ci.TypeKind.BOOL:
                return {"kind": "bool"}
            if pkind == ci.TypeKind.ENUM:
                return {"kind": "enum", "cpp": enum_cpp_name(pointee)}
            if pkind in INT_KINDS:
                return {"kind": "int"}
            if pkind in FLOAT_KINDS:
                return {"kind": "number"}
            return None
        if is_std_string(c):
            return {"kind": "string"}
        if is_std_string_view(c):
            return {"kind": "string_view"}
        return None

    def field_writable(self, cursor, t) -> bool:
        if cursor.is_bitfield():
            return False
        if t.is_const_qualified():
            return False
        c = t.get_canonical()
        kind = c.kind
        if kind == ci.TypeKind.BOOL or kind in INT_KINDS or kind in FLOAT_KINDS or kind == ci.TypeKind.ENUM:
            return True
        if is_std_string(c):
            return True
        if kind == ci.TypeKind.POINTER:
            pointee = c.get_pointee()
            if pointee.get_canonical().kind == ci.TypeKind.RECORD:
                rec = self._record_for_type(pointee)
                return rec is not None and not pointee.is_const_qualified()
        return False

    # ---------- member collection ----------
    def _classify_members(self):
        for info in self.class_by_id:
            if info["cursor"] is None:
                info["own_fields"] = [
                    {
                        "name": name,
                        "type": type_name,
                        "cpp": type_name,
                        "writable": True,
                        "bitfield": False,
                        "owner": info["name"],
                    }
                    for name, type_name in info.get("supplemental_fields", [])
                ]
                info["own_methods"] = []
                info["bases"] = []
                continue
            cursor = info["cursor"]
            info["own_fields"] = []
            info["own_methods"] = []
            info["bases"] = self.base_infos(info)
            for child in cursor.get_children():
                try:
                    kind = child.kind
                except ValueError:
                    continue
                if child.access_specifier != ci.AccessSpecifier.PUBLIC:
                    continue
                if kind == ci.CursorKind.FIELD_DECL:
                    if not child.spelling:
                        continue
                    t = child.type
                    field = {
                        "name": child.spelling,
                        "type": norm(t.spelling),
                        "cpp": info["name"],
                        "writable": self.field_writable(child, t),
                        "bitfield": bool(child.is_bitfield()),
                        "owner": info["name"],
                    }
                    info["own_fields"].append(field)
                    if not self._field_supported(t):
                        self.unsupported_fields[norm(t.spelling)] += 1
                elif kind == ci.CursorKind.CXX_METHOD:
                    if child.access_specifier != ci.AccessSpecifier.PUBLIC:
                        continue
                    if child.is_static_method() or child.is_deleted_method():
                        self.deleted_skipped += int(child.is_deleted_method())
                        continue
                    if (info["name"], child.spelling) in SKIP_UNDEFINED_METHODS:
                        self.skipped_methods["declared but undefined"] += 1
                        continue
                    if child.spelling.startswith("operator") or child.spelling.startswith("~"):
                        continue
                    if child.type.is_function_variadic():
                        self.skipped_methods["variadic"] += 1
                        continue
                    result = self.classify_return(child.result_type)
                    if result is None:
                        self.unsupported_returns[norm(child.result_type.spelling)] += 1
                        continue
                    params = []
                    supported = True
                    for arg in child.get_arguments():
                        param = self.classify_param(arg.type)
                        if param is None:
                            self.skipped_methods[norm(arg.type.spelling)] += 1
                            supported = False
                            break
                        params.append(param)
                    if not supported:
                        continue
                    args = ", ".join(norm(a.type.spelling) for a in child.get_arguments())
                    signature = f"{norm(child.result_type.spelling)} {child.spelling}({args})"
                    if child.is_const_method():
                        signature += " const"
                    info["own_methods"].append({
                        "name": child.spelling,
                        "signature": signature,
                        "result": result,
                        "params": params,
                        "owner": info["name"],
                    })

    def _field_supported(self, t):
        # Getter always exists; this is just a summary counter for types that
        # PushValue will report as unavailable in the browser.
        c = t.get_canonical()
        kind = c.kind
        if kind in (ci.TypeKind.BOOL, ci.TypeKind.ENUM, *INT_KINDS, *FLOAT_KINDS):
            return True
        if is_std_string(c) or is_std_string_view(c):
            return True
        if kind == ci.TypeKind.POINTER:
            p = c.get_pointee()
            return p.get_canonical().kind in CHAR_KINDS or p.get_canonical().kind == ci.TypeKind.RECORD
        if kind in (ci.TypeKind.LVALUEREFERENCE,):
            return True
        if kind == ci.TypeKind.CONSTANTARRAY:
            return True
        return False

    # ---------- dispatch helpers ----------
    def match_token(self, param) -> str:
        k = param["kind"]
        if k == "bool": return "b"
        if k in ("int", "enum"): return "i"
        if k == "number": return "n"
        if k in ("string", "string_view", "cstring"): return "s"
        if k in ("objptr", "objref"): return "o" + str(param["class_id"])
        raise ValueError(k)

    def match_expr(self, param, index: int) -> str:
        k = param["kind"]
        if k == "bool": return f"lua_isboolean(L, {index})"
        if k in ("int", "enum"): return f"lua_isinteger(L, {index})"
        if k == "number": return f"lua_isnumber(L, {index})"
        if k in ("string", "string_view"): return f"lua_isstring(L, {index})"
        if k == "cstring": return f"(lua_isstring(L, {index}) || lua_isnil(L, {index}))"
        if k == "objptr": return f"IsObjectCompatible(L, {index}, {param['class_id']}, true)"
        if k == "objref": return f"IsObjectCompatible(L, {index}, {param['class_id']}, false)"
        raise ValueError(k)

    def emit_method_dispatch(self, info, method, overloaded: bool):
        cid = info["id"]
        name = method["name"]
        fname = f"Invoke_{cid}_{method['index']}"
        params = method["params"]
        lines = [f"static int {fname}(lua_State* L, void* object)"]
        lines.append("{")
        lines.append("    const int aArgc = lua_gettop(L) - 1;")
        arg_count = len(params)
        arg_checks = []
        if overloaded:
            arg_checks = [self.match_expr(p, i + 2) for i, p in enumerate(params)]
        if arg_checks:
            cond = f"aArgc == {arg_count} && " + " && ".join(arg_checks)
        else:
            cond = f"aArgc == {arg_count}"
        lines.append(f"    if ({cond})")
        lines.append("    {")
        lines.append(f"        auto* aSelf = static_cast<::{info['name']}*>(object);")
        call_args = []
        for i, p in enumerate(params):
            idx = i + 2
            k = p["kind"]
            if k == "bool":
                lines.append(f"        bool a{i} = lua_toboolean(L, {idx}) != 0;")
                call_args.append(f"a{i}")
            elif k == "int":
                lines.append(f"        auto a{i} = static_cast<{p['cpp']}>(luaL_checkinteger(L, {idx}));")
                call_args.append(f"a{i}")
            elif k == "number":
                lines.append(f"        auto a{i} = static_cast<{p['cpp']}>(luaL_checknumber(L, {idx}));")
                call_args.append(f"a{i}")
            elif k == "enum":
                lines.append(f"        auto a{i} = static_cast<{p['cpp']}>(luaL_checkinteger(L, {idx}));")
                call_args.append(f"a{i}")
            elif k == "string":
                lines.append(f"        std::string a{i} = ReadStdString(L, {idx});")
                call_args.append(f"a{i}")
            elif k == "string_view":
                lines.append(f"        std::string_view a{i} = ReadStringView(L, {idx});")
                call_args.append(f"a{i}")
            elif k == "cstring":
                lines.append(f"        const char* a{i} = ReadCString(L, {idx});")
                call_args.append(f"a{i}")
            elif k == "objptr":
                lines.append(f"        {p['cls']}* a{i} = ReadObject<{p['cls']}>(L, {idx});")
                call_args.append(f"a{i}")
            elif k == "objref":
                lines.append(f"        {p['cls']}* a{i}p = ReadObject<{p['cls']}>(L, {idx});")
                call_args.append(f"*a{i}p")
            else:
                raise ValueError(k)
        call = f"aSelf->{name}({', '.join(call_args)})"
        if method["result"]["kind"] == "void":
            lines.append(f"        {call};")
            lines.append("        return 0;")
        else:
            lines.append(f"        return PushValue(L, {call});")
        lines.append("    }")
        lines.append(f"    return luaL_error(L, \"no matching overload for {info['name']}::{name}\");")
        lines.append("}")
        return fname, "\n".join(lines)

    # ---------- emission ----------
    def emit(self):
        header_lines = ["// Generated by tools/gen_lua_reflection.py. Do not edit by hand."]
        for path in sorted((SRC / "Lawn").rglob("*.h")):
            header_lines.append(f'#include "{path.relative_to(SRC).as_posix()}"')
        header_lines += [
            '#include "LawnApp.h"',
            '#include "SexyAppFramework/graphics/Color.h"',
            '#include "SexyAppFramework/graphics/Font.h"',
            '#include "SexyAppFramework/graphics/Image.h"',
        ]
        OUT_HEADERS.write_text("\n".join(header_lines) + "\n", encoding="utf-8")

        type_lines = ["// Generated by tools/gen_lua_reflection.py. Do not edit by hand."]
        for info in self.class_by_id:
            type_lines.append(f"template<> struct ReflectedType<::{info['name']}> {{ static constexpr int id = {info['id']}; }};")
        OUT_TYPES.write_text("\n".join(type_lines) + "\n", encoding="utf-8")

        data = ["// Generated by tools/gen_lua_reflection.py. Do not edit by hand."]
        data.append("// This file is included inside an anonymous namespace after helpers are defined.")
        class_method_groups = {}
        for info in self.class_by_id:
            groups = collections.OrderedDict()
            for method in info["own_methods"]:
                groups.setdefault(method["name"], []).append(method)
            class_method_groups[info["id"]] = groups
            for name, methods in groups.items():
                retained = []
                seen = set()
                for method in methods:
                    key = (len(method["params"]), tuple(self.match_token(p) for p in method["params"]))
                    if key in seen:
                        self.duplicate_overloads += 1
                        continue
                    seen.add(key)
                    retained.append(method)
                groups[name] = retained

        class_method_descs = {}
        for info in self.class_by_id:
            cid = info["id"]
            fn_lines = []
            descs = []
            for name, methods in class_method_groups[cid].items():
                if not methods:
                    continue
                # Build one combined dispatcher using the branch blocks.
                combined = [f"static int Dispatch_{cid}_{len(descs)}(lua_State* L, void* object)", "{"]
                combined.append("    const int aArgc = lua_gettop(L) - 1;")
                signature_list = []
                for method in methods:
                    p = method["params"]
                    checks = [self.match_expr(x, i + 2) for i, x in enumerate(p)]
                    cond = f"aArgc == {len(p)}" + (" && " + " && ".join(checks) if checks else "")
                    combined.append(f"    if ({cond})")
                    combined.append("    {")
                    combined.append(f"        auto* aSelf = static_cast<::{info['name']}*>(object);")
                    call_args = []
                    for i, param in enumerate(p):
                        idx = i + 2
                        k = param["kind"]
                        if k == "bool":
                            combined.append(f"        bool a{i} = lua_toboolean(L, {idx}) != 0;")
                            call_args.append(f"a{i}")
                        elif k in ("int", "number", "enum"):
                            fn = "luaL_checknumber" if k == "number" else "luaL_checkinteger"
                            combined.append(f"        auto a{i} = static_cast<{param['cpp']}>({fn}(L, {idx}));")
                            call_args.append(f"a{i}")
                        elif k == "string":
                            combined.append(f"        std::string a{i} = ReadStdString(L, {idx});")
                            call_args.append(f"a{i}")
                        elif k == "string_view":
                            combined.append(f"        std::string_view a{i} = ReadStringView(L, {idx});")
                            call_args.append(f"a{i}")
                        elif k == "cstring":
                            combined.append(f"        const char* a{i} = ReadCString(L, {idx});")
                            call_args.append(f"a{i}")
                        elif k == "objptr":
                            combined.append(f"        {param['cls']}* a{i} = ReadObject<{param['cls']}>(L, {idx});")
                            call_args.append(f"a{i}")
                        elif k == "objref":
                            combined.append(f"        {param['cls']}* a{i}p = ReadObject<{param['cls']}>(L, {idx});")
                            call_args.append(f"*a{i}p")
                        else:
                            raise ValueError(k)
                    signature_list.append(method["signature"])
                    call = f"aSelf->{name}({', '.join(call_args)})"
                    if method["result"]["kind"] == "void":
                        combined.append(f"        {call};")
                        combined.append("        return 0;")
                    else:
                        combined.append(f"        return PushValue(L, {call});")
                    combined.append("    }")
                combined.append(f"    return luaL_error(L, \"no matching overload for {info['name']}::{name}\");")
                combined.append("}")
                fn_lines.append("\n".join(combined))
                dispatch_name = f"Dispatch_{cid}_{len(descs)}"
                descs.append((name, "\n".join(signature_list), dispatch_name))
            class_method_descs[cid] = descs
            info["_method_code"] = fn_lines

        # Emit method descriptors and field descriptors.
        for info in self.class_by_id:
            cid = info["id"]
            fn_code = info.get("_method_code", [])
            if fn_code:
                data.extend(fn_code)
            # fields
            if info["own_fields"]:
                data.append(f"static const FieldDesc kFields_{cid}[] = {{")
                for field in info["own_fields"]:
                    owner = info["name"]
                    if field["bitfield"]:
                        getter = (f"+[](lua_State* L, void* object) -> int {{ "
                                  f"auto* aSelf = static_cast<::{owner}*>(object); "
                                  f"auto aValue = aSelf->{field['name']}; return PushValue(L, aValue); }}")
                    else:
                        getter = (f"+[](lua_State* L, void* object) -> int {{ "
                                  f"auto* aSelf = static_cast<::{owner}*>(object); "
                                  f"auto&& aValue = aSelf->{field['name']}; return PushValue(L, aValue); }}")
                    if field["writable"]:
                        setter = (f"+[](lua_State* L, void* object) -> int {{ "
                                  f"auto* aSelf = static_cast<::{owner}*>(object); "
                                  f"if (!AssignValue(L, 3, aSelf->{field['name']})) return luaL_error(L, \"field {owner}::{field['name']} is not writable\"); "
                                  f"return 0; }}")
                    else:
                        setter = "nullptr"
                    data.append(
                        "    { " + c_string(field["name"]) + ", " + c_string(field["type"]) + ", " +
                        c_string(owner) + ", " + ("true" if field["writable"] else "false") + ", " +
                        getter + ", " + setter + " },"
                    )
                data.append("};")
            if class_method_descs[cid]:
                data.append(f"static const MethodDesc kMethods_{cid}[] = {{")
                for name, signatures, dispatch in class_method_descs[cid]:
                    data.append("    { " + c_string(name) + ", " + c_string(info["name"]) + ", " +
                                c_string(signatures) + ", " + dispatch + " },")
                data.append("};")
            if info["bases"]:
                data.append(f"static const BaseDesc kBases_{cid}[] = {{")
                for base in info["bases"]:
                    caster = (f"+[](void* p) -> void* {{ return static_cast<::{base['name']}*>("
                              f"static_cast<::{info['name']}*>(p)); }}")
                    data.append("    { " + c_string(base["name"]) + ", " + caster + " },")
                data.append("};")

        data.append("static const ClassDesc kReflectedClasses[] = {")
        for info in self.class_by_id:
            cid = info["id"]
            fc = len(info["own_fields"])
            mc = len(class_method_descs[cid])
            bc = len(info["bases"])
            data.append("    { " + c_string(info["name"]) + ", " +
                        (f"kFields_{cid}" if fc else "nullptr") + f", {fc}, " +
                        (f"kMethods_{cid}" if mc else "nullptr") + f", {mc}, " +
                        (f"kBases_{cid}" if bc else "nullptr") + f", {bc} }},")
        data.append("};")
        data.append(f"static constexpr int kReflectedClassCount = {len(self.class_by_id)};")
        OUT_DATA.write_text("\n".join(data) + "\n", encoding="utf-8")

        print(f"classes: {len(self.class_by_id)}")
        print(f"public fields: {sum(len(i['own_fields']) for i in self.class_by_id)}")
        print(f"public callable methods: {sum(len([m for ms in class_method_groups[i['id']].values() for m in ms]) for i in self.class_by_id)}")
        print(f"method groups: {sum(len(class_method_descs[i['id']]) for i in self.class_by_id)}")
        print(f"deleted methods skipped: {self.deleted_skipped}; duplicate overload keys skipped: {self.duplicate_overloads}")
        print("top unsupported method parameter types:")
        for k, v in self.skipped_methods.most_common(10):
            print(f"  {v:4d} {k}")
        print("top unsupported return types:")
        for k, v in self.unsupported_returns.most_common(10):
            print(f"  {v:4d} {k}")
        print("top unreadable field types (viewer will show nil):")
        for k, v in self.unsupported_fields.most_common(10):
            print(f"  {v:4d} {k}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cxx", default=os.environ.get("CXX", "g++"))
    args = parser.parse_args()
    cxx = args.cxx
    if not pathlib.Path(cxx).exists() and not shutil_which(cxx):
        print(f"C++ compiler not found: {cxx}", file=sys.stderr)
        raise SystemExit(1)
    umbrella = write_umbrella()
    clang_args = get_cxx_args(cxx, umbrella)
    index = ci.Index.create()
    translation_unit = index.parse(str(umbrella), args=clang_args,
                                   options=ci.TranslationUnit.PARSE_SKIP_FUNCTION_BODIES)
    errors = [d for d in translation_unit.diagnostics if d.severity >= ci.Diagnostic.Error]
    if errors:
        print("libclang reported errors:", file=sys.stderr)
        for diag in errors[:20]:
            print(f"  {diag.location}: {diag.spelling}", file=sys.stderr)
        raise SystemExit(1)
    Generator(translation_unit).emit()


def shutil_which(program: str):
    import shutil
    return shutil.which(program)


if __name__ == "__main__":
    main()
