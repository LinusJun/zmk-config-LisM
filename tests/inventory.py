#!/usr/bin/env python3
"""Read the pinned LisM build DTS files; never modify firmware or devices.

This is a strict reader of Zephyr's emitted DTS, not a general DTS parser.
Unknown behavior arities, nonnumeric parameters, layout changes or differing
central defaults fail before an inventory is written.
"""
import argparse
import hashlib
import json
import re
from pathlib import Path


def block(text, name):
    hit = re.search(r"(?m)^\s*" + re.escape(name) + r"\s*\{", text)
    if not hit:
        raise ValueError(f"Missing DTS node: {name}")
    start = hit.end()
    depth = 1
    for i in range(start, len(text)):
        depth += (text[i] == "{") - (text[i] == "}")
        if depth == 0:
            return text[start:i]
    raise ValueError(f"Unclosed DTS node: {name}")


def number(text, prop, default=None):
    hit = re.search(r"(?m)^\s*" + re.escape(prop) + r"\s*=\s*<\s*([^>]+)>\s*;", text)
    return int(hit[1].strip(), 0) if hit else default


def string(text, prop, default=None):
    hit = re.search(r"(?m)^\s*" + re.escape(prop) + r'\s*=\s*"([^"]*)"\s*;', text)
    return hit[1] if hit else default


def array(text, prop):
    hit = re.search(r"(?m)^\s*" + re.escape(prop) + r"\s*=\s*<([^>]+)>\s*;", text)
    return [int(x, 0) for x in hit[1].split()] if hit else []


def read_dts(path):
    text = path.read_text()
    arities = {}
    bodies = {}
    for hit in re.finditer(r"(?m)^\s*([a-zA-Z_][\w]*):\s*([\w,@-]+)\s*\{([^{}]*)\};", text):
        arity = number(hit[3], "#binding-cells")
        if arity is not None:
            arities[hit[1]] = arity
            bodies[hit[1]] = hit[3]

    def bindings(node):
        hit = re.search(r"(?m)^\s*bindings\s*=\s*<([^;]+);", node)
        if not hit:
            raise ValueError("Missing bindings")
        raw = hit[1].replace(">", " ").replace("<", " ").replace(",", " ")
        result = []
        for item in re.finditer(r"&([\w]+)\s*([^&]*)", raw):
            alias = item[1]
            params = [int(x, 0) for x in item[2].split()]
            if alias not in arities or len(params) != arities[alias]:
                raise ValueError(f"Unknown/mismatched behavior arity: {alias} {params}")
            if not all(0 <= n <= 0xFFFFFFFF for n in params):
                raise ValueError(f"Parameter outside uint32: {alias}")
            result.append({"behavior": alias, "params": params})
        if not result:
            raise ValueError("Empty bindings")
        return result

    keymap = block(text, "keymap")
    layers = []
    for layer_id in range(8):
        node = block(keymap, "default_layer" if layer_id == 0 else f"layer_{layer_id}")
        values = bindings(node)
        if len(values) != 58:
            raise ValueError(f"Layer {layer_id} has {len(values)} positions")
        layers.append({"id": layer_id, "name": string(node, "display-name"),
                       "status": string(node, "status", "okay"), "bindings": values})
    combos = []
    for hit in re.finditer(r"(?m)^\s*([\w]+)\s*\{([^{}]*)\};", block(text, "combos")):
        node = hit[2]
        values = bindings(node)
        if len(values) != 1:
            raise ValueError("A combo must contain exactly one behavior")
        positions = array(node, "key-positions")
        layer_ids = array(node, "layers")
        if not positions or not all(0 <= p < 58 for p in positions):
            raise ValueError(f"Invalid positions for {hit[1]}")
        if not layer_ids or not all(0 <= n < 8 for n in layer_ids):
            raise ValueError(f"Explicit layer scope required for {hit[1]}")
        combos.append({"source_name": hit[1], "positions": positions, "layers": layer_ids,
                       "binding": values[0], "timeout_ms": number(node, "timeout-ms", 50),
                       "require_prior_idle_ms": number(node, "require-prior-idle-ms", -1),
                       "slow_release": bool(re.search(r"(?m)^\s*slow-release\s*;", node))})
    if len(combos) != 23 or sum(c["layers"] == [1] for c in combos) != 5:
        raise ValueError("Expected current 23 combos, including five Game combos")
    hold_taps = {}
    for alias in ("mt", "lt"):
        node = bodies[alias]
        hold_taps[alias] = {
            "flavor": string(node, "flavor"),
            "tapping_term_ms": number(node, "tapping-term-ms"),
            "quick_tap_ms": number(node, "quick-tap-ms", -1),
            "require_prior_idle_ms": number(node, "require-prior-idle-ms", -1),
            "hold_trigger_key_positions": array(node, "hold-trigger-key-positions"),
            **{p.replace("-", "_"): bool(re.search(r"(?m)^\s*" + p + r"\s*;", node))
               for p in ("retro-tap", "hold-while-undecided", "hold-while-undecided-linger", "hold-trigger-on-release")},
        }
    return {"layers": layers, "combos": combos, "hold_taps": hold_taps,
            "binding_arities": {alias: arities[alias] for alias in sorted({b["behavior"] for l in layers for b in l["bindings"]})}}


