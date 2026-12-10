"""
Unified CLI + Desktop UI entrypoint for Chronicle of Mount Jangbaek Game Designer Tool.

Usage:
  python tools/designer_tool.py ui                          # Launch Desktop GUI
  python tools/designer_tool.py map <subcommand> ...        # Map creation & editing
  python tools/designer_tool.py art <subcommand> ...        # Art upload & verification
  python tools/designer_tool.py art-stage <subcommand> ...  # Art draft staging, preview contact sheet & approval
  python tools/designer_tool.py art-req <subcommand> ...    # Art requirement queue (for LLM)
  python tools/designer_tool.py doc <subcommand> ...        # Design JSON viewer, search & editor
  python tools/designer_tool.py docs <subcommand> ...       # Role-scoped Markdown docs editor (designer/art/code)
  python tools/designer_tool.py socket <subcommand> ...     # Weapon hand-socket editor (data/weapon_sockets.json)
  python tools/designer_tool.py validate [--json]           # Full cross-reference validation
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Any

# Ensure local imports work regardless of working directory
THIS_DIR = Path(__file__).resolve().parent
if str(THIS_DIR) not in sys.path:
    sys.path.insert(0, str(THIS_DIR))

from designer_core import (
    ART_CATEGORIES,
    ART_GEN_PROVIDERS,
    AUDIO_CATEGORIES,
    AUDIO_ROUTING_CONDITIONS,
    AUDIO_ROUTING_SCREENS,
    AUDIO_TARGET_TYPES,
    DESIGN_DOCS,
    DOC_ROLE_ALIASES,
    MAP_CURVE_FUNCTIONS,
    PASSIVE_TRIGGERS,
    SKILL_COST_TYPES,
    SKILL_EFFECT_CATALOG,
    SKILL_KINDS,
    SKILL_SCHOOLS,
    DesignerCore,
)


def _configure_utf8_io() -> None:
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            try:
                stream.reconfigure(encoding="utf-8")
            except Exception:
                pass


def _emit(data: Any, as_json: bool, human_fn=None) -> None:
    if as_json or human_fn is None:
        print(json.dumps(data, ensure_ascii=False, indent=2))
    else:
        human_fn(data)


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="designer_tool.py",
        description="Chronicle of Mount Jangbaek — Game Designer Tool (UI + CLI)",
    )
    parser.add_argument("--root", default=None, help="Optional project root directory override")
    parser.add_argument("--json", action="store_true", dest="as_json", help="Output structured JSON (recommended for LLM/CLI automation)")

    sub = parser.add_subparsers(dest="command")

    # --- UI ---
    p_ui = sub.add_parser("ui", help="Launch the Desktop GUI (tkinter)")
    p_ui.add_argument("--self-test", action="store_true", help="Instantiate all GUI tabs headlessly and exit (for verification)")

    # --- VALIDATE ALL ---
    p_val = sub.add_parser("validate", help="Run full cross-reference validation across maps, art, and all design JSONs")
    p_val.add_argument("--json", action="store_true", dest="as_json")

    # --- 1. MAP ---
    p_map = sub.add_parser("map", help="Map creation, tile editing, flood fill, resize, validation")
    map_sub = p_map.add_subparsers(dest="subcmd", required=True)

    p = map_sub.add_parser("list", help="List all maps and dimensions")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = map_sub.add_parser("show", help="Print a map's tile grid and metadata")
    p.add_argument("map_id")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = map_sub.add_parser("create", help="Create a new tilemap (.txt) and register in data/maps.json")
    p.add_argument("--id", required=True, dest="map_id")
    p.add_argument("--name", required=True)
    p.add_argument("--type", default="field", choices=["town", "field", "boss"], dest="map_type")
    p.add_argument("--width", type=int, default=24)
    p.add_argument("--height", type=int, default=18)
    p.add_argument("--fill-tile", type=int, default=0)
    p.add_argument("--border-tile", type=int, default=6)
    p.add_argument("--json", action="store_true", dest="as_json")

    p = map_sub.add_parser("delete", help="Delete a map from data/maps.json (and its .txt file)")
    p.add_argument("--id", required=True, dest="map_id")
    p.add_argument("--keep-txt", action="store_true")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = map_sub.add_parser("set-tile", help="Set a single tile coordinate (x, y) to tile_id")
    p.add_argument("--id", required=True, dest="map_id")
    p.add_argument("--x", type=int, required=True)
    p.add_argument("--y", type=int, required=True)
    p.add_argument("--tile", type=int, required=True)
    p.add_argument("--json", action="store_true", dest="as_json")

    p = map_sub.add_parser("fill", help="Fill a rectangular region (x0,y0)-(x1,y1) with tile_id")
    p.add_argument("--id", required=True, dest="map_id")
    p.add_argument("--x0", type=int, required=True)
    p.add_argument("--y0", type=int, required=True)
    p.add_argument("--x1", type=int, required=True)
    p.add_argument("--y1", type=int, required=True)
    p.add_argument("--tile", type=int, required=True)
    p.add_argument("--json", action="store_true", dest="as_json")

    p = map_sub.add_parser("rect", help="Place a rectangle by top-left or center anchor + width/height (filled or outline)")
    p.add_argument("--id", required=True, dest="map_id")
    p.add_argument("--tile", type=int, required=True)
    p.add_argument("--x", type=int, required=True, help="Anchor X (top-left X or center X)")
    p.add_argument("--y", type=int, required=True, help="Anchor Y (top-left Y or center Y)")
    p.add_argument("--w", type=int, required=True, help="Rectangle width in tiles (>=1)")
    p.add_argument("--h", type=int, required=True, help="Rectangle height in tiles (>=1)")
    p.add_argument("--anchor", default="top-left", choices=["top-left", "top_left", "center"])
    p.add_argument("--outline", action="store_true", help="Draw hollow rectangle border instead of filled")
    p.add_argument("--thickness", type=int, default=1, help="Border thickness when --outline is set")
    p.add_argument("--symmetry", default="none", choices=["none", "x", "y", "xy"])
    p.add_argument("--json", action="store_true", dest="as_json")

    p = map_sub.add_parser("line", help="Place a straight line of tiles from (x0,y0) to (x1,y1)")
    p.add_argument("--id", required=True, dest="map_id")
    p.add_argument("--tile", type=int, required=True)
    p.add_argument("--x0", type=int, required=True)
    p.add_argument("--y0", type=int, required=True)
    p.add_argument("--x1", type=int, required=True)
    p.add_argument("--y1", type=int, required=True)
    p.add_argument("--thickness", type=int, default=1, help="Line brush thickness (>=1)")
    p.add_argument("--symmetry", default="none", choices=["none", "x", "y", "xy"])
    p.add_argument("--json", action="store_true", dest="as_json")

    p = map_sub.add_parser("curve", help="Place tiles along a math curve (linear, quadratic, sine, cosine, ellipse)")
    p.add_argument("--id", required=True, dest="map_id")
    p.add_argument("--tile", type=int, required=True)
    p.add_argument("--func", required=True, choices=list(MAP_CURVE_FUNCTIONS.keys()), dest="func_type")
    p.add_argument("--axis", default="x", choices=["x", "y"], help="Independent variable axis (x: y=f(x), y: x=f(y))")
    p.add_argument("--start", type=float, default=None, help="Domain start coordinate")
    p.add_argument("--end", type=float, default=None, help="Domain end coordinate")
    p.add_argument("--a", type=float, default=None, help="Slope (linear) or curvature coefficient (quadratic)")
    p.add_argument("--b", type=float, default=None, help="Intercept offset (linear)")
    p.add_argument("--x0", type=float, default=None, help="Reference origin along axis (linear/sine/cosine)")
    p.add_argument("--h", type=float, default=None, help="Vertex axis coordinate (quadratic)")
    p.add_argument("--k", type=float, default=None, help="Vertical/center offset (quadratic/sine/cosine)")
    p.add_argument("--amp", type=float, default=None, help="Amplitude (sine/cosine)")
    p.add_argument("--period", type=float, default=None, help="Wavelength period in tiles (sine/cosine)")
    p.add_argument("--phase", type=float, default=None, help="Phase shift in degrees (sine/cosine)")
    p.add_argument("--cx", type=float, default=None, help="Center X (ellipse)")
    p.add_argument("--cy", type=float, default=None, help="Center Y (ellipse)")
    p.add_argument("--rx", type=float, default=None, help="Radius X (ellipse)")
    p.add_argument("--ry", type=float, default=None, help="Radius Y (ellipse)")
    p.add_argument("--filled", action="store_true", help="Fill interior (ellipse)")
    p.add_argument("--fill-side", default="none", choices=["none", "above", "below"], dest="fill_side")
    p.add_argument("--thickness", type=int, default=1)
    p.add_argument("--symmetry", default="none", choices=["none", "x", "y", "xy"])
    p.add_argument("--json", action="store_true", dest="as_json")

    p = map_sub.add_parser("replace", help="Batch replace one tile ID with another across whole map or a rect")
    p.add_argument("--id", required=True, dest="map_id")
    p.add_argument("--from-tile", type=int, required=True, dest="from_tile")
    p.add_argument("--to-tile", type=int, required=True, dest="to_tile")
    p.add_argument("--rect", default=None, help="Optional region x0,y0,x1,y1")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = map_sub.add_parser("scatter", help="Randomly scatter tiles inside a region (optionally only on a target tile)")
    p.add_argument("--id", required=True, dest="map_id")
    p.add_argument("--tile", type=int, required=True)
    p.add_argument("--x0", type=int, required=True)
    p.add_argument("--y0", type=int, required=True)
    p.add_argument("--x1", type=int, required=True)
    p.add_argument("--y1", type=int, required=True)
    p.add_argument("--density", type=float, default=0.2, help="Probability per tile (0.0~1.0)")
    p.add_argument("--only-on", type=int, default=None, dest="only_on_tile", help="Only place on tiles matching this ID")
    p.add_argument("--seed", type=int, default=None, help="Optional RNG seed for reproducible scatter")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = map_sub.add_parser("flood-fill", help="Flood fill contiguous region starting at (x, y)")
    p.add_argument("--id", required=True, dest="map_id")
    p.add_argument("--x", type=int, required=True)
    p.add_argument("--y", type=int, required=True)
    p.add_argument("--tile", type=int, required=True)
    p.add_argument("--json", action="store_true", dest="as_json")

    p = map_sub.add_parser("resize", help="Resize a map grid")
    p.add_argument("--id", required=True, dest="map_id")
    p.add_argument("--width", type=int, required=True)
    p.add_argument("--height", type=int, required=True)
    p.add_argument("--fill-tile", type=int, default=0)
    p.add_argument("--json", action="store_true", dest="as_json")

    p = map_sub.add_parser("validate", help="Validate all maps, warps, and entity spawns")
    p.add_argument("--json", action="store_true", dest="as_json")

    # --- 2. ART UPLOAD & MAPPING ---
    p_art = sub.add_parser("art", help="Art resource upload, listing, removal, verification")
    art_sub = p_art.add_subparsers(dest="subcmd", required=True)

    p = art_sub.add_parser("list", help="List all art resources mapped in data/art_mapping.txt")
    p.add_argument("--category", default="all", choices=["all"] + list(ART_CATEGORIES.keys()))
    p.add_argument("--json", action="store_true", dest="as_json")

    p = art_sub.add_parser("upload", help="Upload/convert image to PNG, place in assets/, register in art_mapping.txt")
    p.add_argument("--file", required=True, dest="source_file")
    p.add_argument("--category", required=True, choices=list(ART_CATEGORIES.keys()))
    p.add_argument("--id", type=int, default=None, dest="art_id")
    p.add_argument("--name", default=None, dest="target_name")
    p.add_argument("--resize", default=None, help="Optional WxH resize (nearest-neighbor), e.g. 32x32")
    p.add_argument("--concept", default="", help="Art concept note to sync into docs/art/art_resources.md")
    p.add_argument("--fulfill-request", default=None, help="Optional REQ-XXX ID to mark fulfilled")
    p.add_argument("--overwrite", action="store_true", help="Allow replacing an existing Art ID")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = art_sub.add_parser("remove", help="Remove an Art ID from data/art_mapping.txt")
    p.add_argument("--id", type=int, required=True, dest="art_id")
    p.add_argument("--delete-file", action="store_true")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = art_sub.add_parser("verify", help="Verify all mapped art files exist on disk")
    p.add_argument("--json", action="store_true", dest="as_json")

    # --- 3. ART RESOURCE REQUIREMENTS (LLM QUEUE) ---
    p_req = sub.add_parser("art-req", help="Manage pending art resource requirements for LLM image generation")
    req_sub = p_req.add_subparsers(dest="subcmd", required=True)

    p = req_sub.add_parser("list", help="List art resource requests (default: pending)")
    p.add_argument("--status", default="pending", choices=["pending", "fulfilled", "cancelled", "all"])
    p.add_argument("--json", action="store_true", dest="as_json")

    p = req_sub.add_parser("add", help="Register a new 'pending' art resource requirement")
    p.add_argument("--title", required=True)
    p.add_argument("--prompt", required=True, help="Short description / prompt for the required art asset")
    p.add_argument("--category", default="items", choices=list(ART_CATEGORIES.keys()))
    p.add_argument("--size", default=None, help="Target pixel dimensions, e.g. 32x32 or 160x40")
    p.add_argument("--art-id", type=int, default=None, dest="suggested_art_id")
    p.add_argument("--target-path", default="")
    p.add_argument("--notes", default="")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = req_sub.add_parser("update", help="Update an existing art requirement")
    p.add_argument("--id", required=True, dest="request_id")
    p.add_argument("--title", default=None)
    p.add_argument("--prompt", default=None)
    p.add_argument("--category", default=None, choices=list(ART_CATEGORIES.keys()))
    p.add_argument("--size", default=None)
    p.add_argument("--status", default=None, choices=["pending", "fulfilled", "cancelled"])
    p.add_argument("--notes", default=None)
    p.add_argument("--json", action="store_true", dest="as_json")

    p = req_sub.add_parser("fulfill", help="Mark an art requirement as fulfilled and link to an Art ID")
    p.add_argument("--id", required=True, dest="request_id")
    p.add_argument("--art-id", type=int, required=True, dest="art_id")
    p.add_argument("--path", default=None, dest="final_path")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = req_sub.add_parser("delete", help="Delete an art requirement")
    p.add_argument("--id", required=True, dest="request_id")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = req_sub.add_parser("providers", help="List supported AI image generation providers & API key readiness")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = req_sub.add_parser("generate", help="Call an AI image generation model for pending art requirement(s) and stage drafts into art_staging/")
    p.add_argument("--id", default=None, dest="request_id", help="Specific REQ-XXX ID (or comma-separated list); omit or use --all-pending for all pending requests")
    p.add_argument("--all-pending", action="store_true", dest="all_pending", help="Generate drafts for all currently pending art requests")
    p.add_argument("--provider", default=None, choices=list(ART_GEN_PROVIDERS.keys()), help="Image generation provider (default: saved config or gemini_image)")
    p.add_argument("--model", default="", help="Optional model ID override")
    p.add_argument("--api-key", default=None, dest="api_key", help="Optional API key override (otherwise uses local config or env var)")
    p.add_argument("--endpoint", default="", help="Optional custom HTTP endpoint URL (e.g. local SD WebUI)")
    p.add_argument("--variants", type=int, default=3, help="Number of draft variants per request (1..6, default: 3 -> v1_A/B/C)")
    p.add_argument("--no-remove-bg", action="store_true", dest="no_remove_bg", help="Disable automatic RGBA border background removal")
    p.add_argument("--style", default="", dest="extra_style", help="Optional extra style directive appended to prompt")
    p.add_argument("--json", action="store_true", dest="as_json")

    # --- 4. DESIGN DOCUMENT (JSON) EDITOR & SEARCH ---
    p_doc = sub.add_parser("doc", help="Inspect, search, and edit game design JSON documents")
    doc_sub = p_doc.add_subparsers(dest="subcmd", required=True)

    p = doc_sub.add_parser("list", help="List all supported design JSON documents and record counts")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = doc_sub.add_parser("search", help="Search across one or all design JSON documents")
    p.add_argument("--query", required=True)
    p.add_argument("--doc", default=None, choices=list(DESIGN_DOCS.keys()))
    p.add_argument("--json", action="store_true", dest="as_json")

    p = doc_sub.add_parser("get", help="Get all records or a single record by ID from a design JSON")
    p.add_argument("--doc", required=True, choices=list(DESIGN_DOCS.keys()))
    p.add_argument("--id", default=None, dest="record_id")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = doc_sub.add_parser("set", help="Edit field(s) of a record in a design JSON")
    p.add_argument("--doc", required=True, choices=list(DESIGN_DOCS.keys()))
    p.add_argument("--id", required=True, dest="record_id")
    p.add_argument("--field", default=None, help="Single field name to modify")
    p.add_argument("--value", default=None, help="New value for --field (auto-coerced to field type)")
    p.add_argument("--patch-json", default=None, help="JSON object of multiple field updates")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = doc_sub.add_parser("add", help="Add a new record to a design JSON")
    p.add_argument("--doc", required=True, choices=list(DESIGN_DOCS.keys()))
    p.add_argument("--json-data", required=True, help="JSON object string for the new record")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = doc_sub.add_parser("delete", help="Delete a record by ID from a design JSON")
    p.add_argument("--doc", required=True, choices=list(DESIGN_DOCS.keys()))
    p.add_argument("--id", required=True, dest="record_id")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = doc_sub.add_parser("validate", help="Validate all design JSON schemas & cross-references")
    p.add_argument("--json", action="store_true", dest="as_json")

    # --- 5. LOBBY SCREEN EDITOR ---
    p_lob = sub.add_parser("lobby", help="Edit lobby/title screen layout, background, and elements (data/ui_layout.json)")
    lob_sub = p_lob.add_subparsers(dest="subcmd", required=True)

    p = lob_sub.add_parser("show", help="Show lobby screen layout and all elements")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = lob_sub.add_parser("set-bg", help="Set lobby vertical gradient background colors (R,G,B,A or #RRGGBB)")
    p.add_argument("--top", default=None, help="Top RGBA color, e.g. 18,22,34,255 or #121622")
    p.add_argument("--bottom", default=None, help="Bottom RGBA color, e.g. 38,20,26,255 or #26141a")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = lob_sub.add_parser("set", help="Edit a lobby screen element's position, size, style, art, or text")
    p.add_argument("--id", required=True, dest="elem_id")
    p.add_argument("--x", type=int, default=None)
    p.add_argument("--y", type=int, default=None)
    p.add_argument("--width", type=int, default=None)
    p.add_argument("--height", type=int, default=None)
    p.add_argument("--visible", default=None, choices=["true", "false"])
    p.add_argument("--art-id", type=int, default=None, dest="art_id")
    p.add_argument("--font-size", type=int, default=None, dest="font_size")
    p.add_argument("--text-key", default=None, dest="text_key")
    p.add_argument("--text", default=None)
    p.add_argument("--align", default=None, choices=["left", "center", "right"])
    p.add_argument("--color", default=None)
    p.add_argument("--bg-color", default=None, dest="bg_color")
    p.add_argument("--hover-color", default=None, dest="hover_color")
    p.add_argument("--border-color", default=None, dest="border_color")
    p.add_argument("--patch-json", default=None)
    p.add_argument("--json", action="store_true", dest="as_json")

    p = lob_sub.add_parser("add", help="Add a custom element (text/sprite/panel/button) to the lobby screen")
    p.add_argument("--json-data", required=True)
    p.add_argument("--json", action="store_true", dest="as_json")

    p = lob_sub.add_parser("delete", help="Delete an element from the lobby screen")
    p.add_argument("--id", required=True, dest="elem_id")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = lob_sub.add_parser("reset", help="Reset lobby screen layout to defaults")
    p.add_argument("--json", action="store_true", dest="as_json")

    # --- 6. IN-PLAY UI (HUD & POPUPS) EDITOR ---
    p_hud = sub.add_parser("ui-hud", help="Edit in-play HUD & popup UI layout (data/ui_layout.json)")
    hud_sub = p_hud.add_subparsers(dest="subcmd", required=True)

    p = hud_sub.add_parser("list", help="List all in-play UI widgets and their geometry")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = hud_sub.add_parser("get", help="Show a single in-play UI widget spec")
    p.add_argument("--id", required=True, dest="widget_id")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = hud_sub.add_parser("set", help="Edit an in-play UI widget's position, size, visibility, or colors")
    p.add_argument("--id", required=True, dest="widget_id")
    p.add_argument("--x", type=int, default=None)
    p.add_argument("--y", type=int, default=None)
    p.add_argument("--width", type=int, default=None)
    p.add_argument("--height", type=int, default=None)
    p.add_argument("--visible", default=None, choices=["true", "false"])
    p.add_argument("--cell-size", type=int, default=None, dest="cell_size")
    p.add_argument("--bg-color", default=None, dest="bg_color")
    p.add_argument("--border-color", default=None, dest="border_color")
    p.add_argument("--accent-color", default=None, dest="accent_color")
    p.add_argument("--patch-json", default=None)
    p.add_argument("--json", action="store_true", dest="as_json")

    p = hud_sub.add_parser("reset", help="Reset in-play UI layout to defaults")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = hud_sub.add_parser("validate", help="Validate data/ui_layout.json references and bounds")
    p.add_argument("--json", action="store_true", dest="as_json")

    # --- 7. SKILL PIPELINE COMPOSER ---
    p_sk = sub.add_parser("skill", help="Compose and edit data-driven skill pipelines (data/skills.json)")
    sk_sub = p_sk.add_subparsers(dest="subcmd", required=True)

    p = sk_sub.add_parser("effects", help="List all registered atomic skill effect handlers and parameters")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = sk_sub.add_parser("config", help="View or update global skill slot & default gyeonggong config")
    p.add_argument("--default-slots", type=int, default=None, dest="default_slots")
    p.add_argument("--max-slots", type=int, default=None, dest="max_slots")
    p.add_argument("--expand-cost", type=int, default=None, dest="expand_cost")
    p.add_argument("--default-equipped", default=None, help="Comma-separated default equipped active skill IDs")
    p.add_argument("--default-gyeonggong", default=None, dest="default_gyeonggong", help="Default equipped Gyeonggong skill ID (empty to clear)")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = sk_sub.add_parser("list", help="List all skills and their composed effect pipelines")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = sk_sub.add_parser("show", help="Show a skill's full spec and nested effect pipeline tree")
    p.add_argument("--id", required=True, dest="skill_id")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = sk_sub.add_parser("create", help="Create a new active/passive skill in data/skills.json")
    p.add_argument("--id", required=True, dest="skill_id")
    p.add_argument("--name", required=True)
    p.add_argument("--school", default="martial", choices=list(SKILL_SCHOOLS))
    p.add_argument("--kind", default="active", choices=list(SKILL_KINDS))
    p.add_argument("--passive-trigger", default="none", choices=list(PASSIVE_TRIGGERS), dest="passive_trigger")
    p.add_argument("--passive-threshold", type=float, default=0.35, dest="passive_threshold")
    p.add_argument("--passive-bonus-json", default=None, dest="passive_bonus_json", help="Optional JSON dict of always-on passive bonus_stats")
    p.add_argument("--desc", default="", dest="description")
    p.add_argument("--icon", type=int, default=602, dest="icon_art_id")
    p.add_argument("--cost-type", default="mp", choices=list(SKILL_COST_TYPES), dest="cost_type")
    p.add_argument("--cost", type=int, default=20, dest="cost_amount")
    p.add_argument("--costs-json", default=None, dest="costs_json", help="Multi-cost JSON array, e.g. '[{\"type\":\"mp\",\"amount\":20},{\"type\":\"cast\",\"amount\":1.5}]'")
    p.add_argument("--cast-time", type=float, default=None, dest="cast_time", help="Casting time in seconds")
    p.add_argument("--cast-anim", default=None, dest="cast_anim", help="Casting animation state ('meditate' | 'dosul')")
    p.add_argument("--cast-fx-style", default=None, dest="cast_fx_style", help="Casting FX style ('qi_gather' | 'dosul_circle' | 'charge_aura')")
    p.add_argument("--cooldown", type=float, default=4.0)
    p.add_argument("--unlock-level", type=int, default=1, dest="unlock_level")
    p.add_argument("--cast-glyph", default="", dest="cast_glyph", help="Optional Hanja/Hangul glyph shown inside circular Dosul halo behind player")
    p.add_argument("--cast-halo-color", default=None, dest="cast_halo_color", help="Optional RGBA color 'R,G,B,A' for circular halo rings")
    p.add_argument("--cast-glyph-color", default=None, dest="cast_glyph_color", help="Optional RGBA color 'R,G,B,A' for central glyph")
    p.add_argument("--cast-halo-duration", type=float, default=None, dest="cast_halo_duration", help="Optional halo FX duration in seconds")
    p.add_argument("--effects-json", default=None, dest="effects_json", help="Optional JSON array of effects")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = sk_sub.add_parser("duplicate", help="Duplicate an existing skill with its entire effect pipeline")
    p.add_argument("--id", required=True, dest="skill_id")
    p.add_argument("--new-id", required=True, dest="new_id")
    p.add_argument("--name", default=None)
    p.add_argument("--json", action="store_true", dest="as_json")

    p = sk_sub.add_parser("set-meta", help="Edit a skill's metadata (name, school, kind, passive trigger, cost, cooldown)")
    p.add_argument("--id", required=True, dest="skill_id")
    p.add_argument("--name", default=None)
    p.add_argument("--school", default=None, choices=list(SKILL_SCHOOLS))
    p.add_argument("--kind", default=None, choices=list(SKILL_KINDS))
    p.add_argument("--passive-trigger", default=None, choices=list(PASSIVE_TRIGGERS), dest="passive_trigger")
    p.add_argument("--passive-threshold", type=float, default=None, dest="passive_threshold")
    p.add_argument("--passive-bonus-json", default=None, dest="passive_bonus_json")
    p.add_argument("--desc", default=None, dest="description")
    p.add_argument("--icon", type=int, default=None, dest="icon_art_id")
    p.add_argument("--cost-type", default=None, choices=list(SKILL_COST_TYPES), dest="cost_type")
    p.add_argument("--cost", type=int, default=None, dest="cost_amount")
    p.add_argument("--costs-json", default=None, dest="costs_json", help="Multi-cost JSON array, e.g. '[{\"type\":\"mp\",\"amount\":20},{\"type\":\"hp\",\"amount\":10},{\"type\":\"cast\",\"amount\":1.2}]'")
    p.add_argument("--cast-time", type=float, default=None, dest="cast_time")
    p.add_argument("--cast-anim", default=None, dest="cast_anim")
    p.add_argument("--cast-fx-style", default=None, dest="cast_fx_style")
    p.add_argument("--cooldown", type=float, default=None)
    p.add_argument("--unlock-level", type=int, default=None, dest="unlock_level")
    p.add_argument("--cast-glyph", default=None, dest="cast_glyph", help="Hanja/Hangul glyph for circular Dosul halo (empty string clears)")
    p.add_argument("--cast-halo-color", default=None, dest="cast_halo_color", help="RGBA color 'R,G,B,A' for circular halo rings")
    p.add_argument("--cast-glyph-color", default=None, dest="cast_glyph_color", help="RGBA color 'R,G,B,A' for central glyph")
    p.add_argument("--cast-halo-duration", type=float, default=None, dest="cast_halo_duration", help="Halo FX duration in seconds")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = sk_sub.add_parser("delete", help="Delete a skill from data/skills.json")
    p.add_argument("--id", required=True, dest="skill_id")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = sk_sub.add_parser("add-effect", help="Add an atomic effect node to root or nested on_hit/on_explode branch")
    p.add_argument("--id", required=True, dest="skill_id")
    p.add_argument("--type", required=True, choices=list(SKILL_EFFECT_CATALOG.keys()), dest="effect_type")
    p.add_argument("--parent", default=None, dest="parent_path", help="Parent node path e.g. '0' or '0.on_hit.0'")
    p.add_argument("--branch", default=None, choices=["on_hit", "on_explode"])
    p.add_argument("--index", type=int, default=None)
    p.add_argument("--params-json", default=None, dest="params_json", help="JSON object of effect parameters")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = sk_sub.add_parser("set-effect", help="Update parameter(s) of a pipeline effect node by path")
    p.add_argument("--id", required=True, dest="skill_id")
    p.add_argument("--path", required=True, dest="node_path", help="Node path e.g. '0' or '0.on_hit.0.on_explode.1'")
    p.add_argument("--field", default=None)
    p.add_argument("--value", default=None)
    p.add_argument("--params-json", default=None, dest="params_json")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = sk_sub.add_parser("remove-effect", help="Remove a pipeline effect node by path")
    p.add_argument("--id", required=True, dest="skill_id")
    p.add_argument("--path", required=True, dest="node_path")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = sk_sub.add_parser("move-effect", help="Move an effect node up or down within its sibling list")
    p.add_argument("--id", required=True, dest="skill_id")
    p.add_argument("--path", required=True, dest="node_path")
    p.add_argument("--dir", required=True, choices=["up", "down"], dest="direction")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = sk_sub.add_parser("validate", help="Validate data/skills.json effect types, art IDs, costs, and slot bounds")
    p.add_argument("--json", action="store_true", dest="as_json")

    # --- 8. ROLE-SCOPED MARKDOWN DOCS EDITOR (docs/designer, docs/art, docs/code) ---
    role_choices = list(DOC_ROLE_ALIASES.keys())
    p_docs = sub.add_parser("docs", help="Read and edit role-scoped Markdown docs under docs/{designer,art,code}/")
    docs_sub = p_docs.add_subparsers(dest="subcmd", required=True)

    p = docs_sub.add_parser("list", help="List Markdown docs for one role or all roles")
    p.add_argument("--role", default="all", choices=["all"] + role_choices)
    p.add_argument("--json", action="store_true", dest="as_json")

    p = docs_sub.add_parser("read", help="Read a Markdown doc inside a role's directory")
    p.add_argument("--role", required=True, choices=role_choices)
    p.add_argument("--file", required=True, dest="doc_file")
    p.add_argument("--start-line", type=int, default=None, dest="start_line")
    p.add_argument("--end-line", type=int, default=None, dest="end_line")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = docs_sub.add_parser("write", help="Overwrite (or create with --create) a Markdown doc inside a role's directory")
    p.add_argument("--role", required=True, choices=role_choices)
    p.add_argument("--file", required=True, dest="doc_file")
    p.add_argument("--content", default=None)
    p.add_argument("--content-file", default=None, dest="content_file", help="Read UTF-8 Markdown content from file")
    p.add_argument("--create", action="store_true", help="Allow creating a new .md file in docs/<role>/")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = docs_sub.add_parser("replace", help="Replace exact text inside a role's Markdown doc")
    p.add_argument("--role", required=True, choices=role_choices)
    p.add_argument("--file", required=True, dest="doc_file")
    p.add_argument("--target", default=None)
    p.add_argument("--target-file", default=None, dest="target_file")
    p.add_argument("--replacement", default=None)
    p.add_argument("--replacement-file", default=None, dest="replacement_file")
    p.add_argument("--all", action="store_true", dest="replace_all", help="Replace all occurrences instead of first")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = docs_sub.add_parser("set-section", help="Replace (or append) a Markdown heading section in a role's doc")
    p.add_argument("--role", required=True, choices=role_choices)
    p.add_argument("--file", required=True, dest="doc_file")
    p.add_argument("--heading", required=True, help="Exact heading text, e.g. '## 2. 세계관' or '2. 세계관'")
    p.add_argument("--content", default=None)
    p.add_argument("--content-file", default=None, dest="content_file")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = docs_sub.add_parser("append", help="Append Markdown lines/rows to a role's doc")
    p.add_argument("--role", required=True, choices=role_choices)
    p.add_argument("--file", required=True, dest="doc_file")
    p.add_argument("--content", default=None)
    p.add_argument("--content-file", default=None, dest="content_file")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = docs_sub.add_parser("delete", help="Delete a Markdown doc inside a role's directory")
    p.add_argument("--role", required=True, choices=role_choices)
    p.add_argument("--file", required=True, dest="doc_file")
    p.add_argument("--json", action="store_true", dest="as_json")

    # --- 9. ART STAGING & REVIEW WORKFLOW (art_staging/) ---
    p_stg = sub.add_parser("art-stage", help="Stage candidate art drafts for visual review before promoting to assets/")
    stg_sub = p_stg.add_subparsers(dest="subcmd", required=True)

    p = stg_sub.add_parser("create", help="Create a new art review staging session under art_staging/<id>/")
    p.add_argument("--id", required=True, dest="session_id")
    p.add_argument("--category", required=True, choices=list(ART_CATEGORIES.keys()))
    p.add_argument("--art-id", type=int, default=None, dest="art_id")
    p.add_argument("--name", default="", dest="target_name", help="Target PNG stem when promoted, e.g. mountain_tiger")
    p.add_argument("--size", default="", dest="target_size", help="Expected pixel size note, e.g. 160x40 or 320x80")
    p.add_argument("--concept", default="", help="Art concept description for docs/art/art_resources.md")
    p.add_argument("--fulfill-request", default=None, dest="fulfill_request")
    p.add_argument("--prompt", default="", help="Base generation prompt / user request")
    p.add_argument("--notes", default="")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = stg_sub.add_parser("add", help="Add a candidate PNG to a staging session and rebuild preview_sheet.png")
    p.add_argument("--session", required=True, dest="session_id")
    p.add_argument("--file", required=True, dest="source_file")
    p.add_argument("--label", default=None, help="Candidate label (e.g. v1_A, v1_B, v2_A; auto-assigned if omitted)")
    p.add_argument("--prompt", default="", help="Prompt / variation note for this candidate")
    p.add_argument("--notes", default="")
    p.add_argument("--resize", default=None, help="Optional WxH nearest-neighbor resize")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = stg_sub.add_parser("feedback", help="Record user review feedback in a staging session manifest")
    p.add_argument("--session", required=True, dest="session_id")
    p.add_argument("--text", required=True)
    p.add_argument("--json", action="store_true", dest="as_json")

    p = stg_sub.add_parser("preview", help="Rebuild preview_sheet.png contact sheet for a staging session")
    p.add_argument("--session", required=True, dest="session_id")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = stg_sub.add_parser("list", help="List art staging review sessions")
    p.add_argument("--status", default="all", choices=["all", "active", "review", "hold", "approved", "discarded"])
    p.add_argument("--json", action="store_true", dest="as_json")

    p = stg_sub.add_parser("show", help="Show full manifest and candidate paths for a staging session")
    p.add_argument("--session", required=True, dest="session_id")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = stg_sub.add_parser("decide", help="Save review decision: select 1 or multiple candidates, hold (defer all), or reset")
    p.add_argument("--session", required=True, dest="session_id")
    p.add_argument("--select", default=None, help="Comma-separated candidate labels to adopt (e.g. v1_A or v1_A,v1_B,v1_C)")
    p.add_argument("--hold", action="store_true", help="Defer/hold all candidates for later revision")
    p.add_argument("--reset", action="store_true", help="Reset decision back to undecided (review)")
    p.add_argument("--note", default="", help="Optional review/revision note")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = stg_sub.add_parser("decisions", help="Summarize saved review decisions across staging sessions")
    p.add_argument("--status", default="active", choices=["all", "active", "review", "hold", "approved"])
    p.add_argument("--json", action="store_true", dest="as_json")

    p = stg_sub.add_parser("apply-decisions", help="Batch-promote all sessions marked with selected candidate(s) (skips hold/undecided)")
    p.add_argument("--sessions", default=None, help="Optional comma-separated session IDs to apply")
    p.add_argument("--overwrite", action="store_true", default=True, help="Allow replacing existing Art ID on primary candidate")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = stg_sub.add_parser("approve", help="Promote 1 or comma-separated multiple candidates into assets/ via art upload")
    p.add_argument("--session", required=True, dest="session_id")
    p.add_argument("--candidate", required=True, help="Candidate label(s) to promote, e.g. v1_B or v1_A,v1_B,v1_C")
    p.add_argument("--overwrite", action="store_true", help="Allow replacing an existing Art ID")
    p.add_argument("--art-id", type=int, default=None, dest="art_id", help="Optional Art ID override")
    p.add_argument("--name", default=None, dest="target_name", help="Optional target filename stem override")
    p.add_argument("--concept", default=None, help="Optional concept note override")
    p.add_argument("--fulfill-request", default=None, dest="fulfill_request")
    p.add_argument("--resize", default=None, help="Optional WxH nearest-neighbor resize on promotion")
    p.add_argument("--cleanup", action="store_true", help="Delete the staging session folder after promotion")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = stg_sub.add_parser("discard", help="Delete (or mark discarded with --keep-files) a staging session")
    p.add_argument("--session", required=True, dest="session_id")
    p.add_argument("--keep-files", action="store_true", dest="keep_files")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = stg_sub.add_parser("clean", help="Batch-delete staging sessions matching status (default: approved)")
    p.add_argument("--status", default="approved", choices=["approved", "discarded", "all"])
    p.add_argument("--json", action="store_true", dest="as_json")

    # --- 10. WEAPON HAND-SOCKET EDITOR (data/weapon_sockets.json) ---
    p_sock = sub.add_parser("socket", help="Inspect and edit per-sheet 8-dir x 4-frame weapon hand sockets")
    sock_sub = p_sock.add_subparsers(dest="subcmd", required=True)

    p = sock_sub.add_parser("list", help="List all registered animation sheets in data/weapon_sockets.json")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = sock_sub.add_parser("get", help="Get weapon sockets for a sheet (or specific dir/frame)")
    p.add_argument("--art-id", type=int, required=True, dest="art_id")
    p.add_argument("--dir", type=int, default=None, dest="direction")
    p.add_argument("--frame", type=int, default=None)
    p.add_argument("--json", action="store_true", dest="as_json")

    p = sock_sub.add_parser("set", help="Set hand socket (x, y, angle, behind) for a sheet dir/frame")
    p.add_argument("--art-id", type=int, required=True, dest="art_id")
    p.add_argument("--dir", type=int, required=True, dest="direction")
    p.add_argument("--frame", type=int, required=True)
    p.add_argument("--x", type=float, required=True)
    p.add_argument("--y", type=float, required=True)
    p.add_argument("--angle", type=float, default=None)
    p.add_argument("--behind", default=None, choices=["true", "false"])
    p.add_argument("--json", action="store_true", dest="as_json")

    p = sock_sub.add_parser("mirror", help="Auto-mirror symmetric East<->West directions (SE<->SW, E<->W, NE<->NW)")
    p.add_argument("--art-id", type=int, required=True, dest="art_id")
    p.add_argument("--from-left", action="store_true", dest="from_left", help="Mirror West->East instead of East->West")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = sock_sub.add_parser("copy", help="Copy all 8x4 sockets from one sheet Art ID to another (e.g. 103 -> 105)")
    p.add_argument("--src", type=int, required=True, dest="src_art_id")
    p.add_argument("--dst", type=int, required=True, dest="dst_art_id")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = sock_sub.add_parser("add-sheet", help="Register a new animation Art ID sheet into data/weapon_sockets.json")
    p.add_argument("--art-id", type=int, required=True, dest="art_id")
    p.add_argument("--name", default="")
    p.add_argument("--frame-width", type=int, default=96, dest="frame_width")
    p.add_argument("--frame-height", type=int, default=96, dest="frame_height")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = sock_sub.add_parser("validate", help="Validate data/weapon_sockets.json")
    p.add_argument("--json", action="store_true", dest="as_json")

    # --- 11. STORY / SCENARIO DRAFT & FEEDBACK WORKFLOW (docs/designer/story/) ---
    p_st = sub.add_parser("story", help="Manage versioned story/scenario drafts, feedback logs, and Markdown review sheets")
    st_sub = p_st.add_subparsers(dest="subcmd", required=True)

    p = st_sub.add_parser("list", help="List story scenario drafts and review statuses")
    p.add_argument("--status", default="all", choices=["all", "draft", "review", "approved"])
    p.add_argument("--json", action="store_true", dest="as_json")

    p = st_sub.add_parser("show", help="Show a story scenario JSON and paths")
    p.add_argument("--id", required=True, dest="story_id")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = st_sub.add_parser("create", help="Create a story scenario draft and auto-render its Markdown review sheet")
    p.add_argument("--id", required=True, dest="story_id")
    p.add_argument("--json-file", default=None, dest="json_file")
    p.add_argument("--json-data", default=None, dest="json_data")
    p.add_argument("--status", default="review", choices=["draft", "review", "approved"])
    p.add_argument("--overwrite", action="store_true")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = st_sub.add_parser("revise", help="Bump story version with updated fields and regenerate Markdown sheet")
    p.add_argument("--id", required=True, dest="story_id")
    p.add_argument("--json-file", default=None, dest="json_file")
    p.add_argument("--json-data", default=None, dest="json_data")
    p.add_argument("--note", default="피드백 반영 개정")
    p.add_argument("--resolve-feedback", action="store_true", dest="resolve_feedback")
    p.add_argument("--status", default=None, choices=["draft", "review", "approved"])
    p.add_argument("--json", action="store_true", dest="as_json")

    p = st_sub.add_parser("feedback", help="Record structured designer/user feedback on a story scenario or chapter")
    p.add_argument("--id", required=True, dest="story_id")
    p.add_argument("--target", default="general", help="Target chapter/section e.g. general, title, ch1, ch3")
    p.add_argument("--text", required=True)
    p.add_argument("--json", action="store_true", dest="as_json")

    p = st_sub.add_parser("resolve", help="Mark a feedback entry as resolved")
    p.add_argument("--id", required=True, dest="story_id")
    p.add_argument("--fb-id", required=True, dest="feedback_id")
    p.add_argument("--note", default="반영 완료")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = st_sub.add_parser("approve", help="Approve a reviewed story scenario")
    p.add_argument("--id", required=True, dest="story_id")
    p.add_argument("--note", default="시나리오 최종 승인")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = st_sub.add_parser("render", help="Regenerate the Markdown review sheet from the story JSON")
    p.add_argument("--id", required=True, dest="story_id")
    p.add_argument("--json", action="store_true", dest="as_json")

    # --- 12. BOSS ATOMIC-ACTION BEHAVIOR TREE & RL MDP EDITOR (data/bosses.json) ---
    p_bt = sub.add_parser("boss-bt", help="Inspect and edit atomic-action Boss Behavior Trees (RL MDP action space)")
    bt_sub = p_bt.add_subparsers(dest="subcmd", required=True)

    p = bt_sub.add_parser("actions", help="List all discrete Boss MDP atomic actions (0..7)")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = bt_sub.add_parser("list", help="List bosses and their behavior tree status")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = bt_sub.add_parser("show", help="Show a boss behavior tree")
    p.add_argument("--id", required=True, dest="boss_id")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = bt_sub.add_parser("set", help="Replace a boss behavior_tree root from JSON")
    p.add_argument("--id", required=True, dest="boss_id")
    p.add_argument("--json-file", default=None, dest="json_file")
    p.add_argument("--json-data", default=None, dest="json_data")
    p.add_argument("--json", action="store_true", dest="as_json")

    # --- 13. REGION EXPECTED-LEVEL & MONSTER ARCHETYPE BALANCE ---
    p_bal = sub.add_parser("balance", help="Region expected-level & monster archetype auto-balance engine")
    bal_sub = p_bal.add_subparsers(dest="subcmd", required=True)

    p = bal_sub.add_parser("summary", help="Show region expected levels and monster archetype/stat summary")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = bal_sub.add_parser("archetypes", help="List available monster stat archetypes (bruiser/agile/mystic/tank/balanced)")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = bal_sub.add_parser("region", help="Set a map's expected_level and optionally auto-scale its native monsters")
    p.add_argument("--map", required=True, dest="map_id")
    p.add_argument("--level", required=True, type=int)
    p.add_argument("--no-scale", action="store_true", dest="no_scale")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = bal_sub.add_parser("monster", help="Set a monster's level, archetype, EXP reward, and/or gold reward")
    p.add_argument("--id", required=True, dest="monster_id")
    p.add_argument("--level", type=int, default=None)
    p.add_argument("--archetype", choices=["bruiser", "agile", "mystic", "tank", "balanced"], default=None)
    p.add_argument("--exp", type=int, default=None, dest="exp_reward", help="Direct monster EXP reward override")
    p.add_argument("--gold", type=int, default=None, dest="gold_reward", help="Direct monster gold reward override")
    p.add_argument("--no-recompute", action="store_true", dest="no_recompute")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = bal_sub.add_parser("drop-add", help="Add or update a loot drop entry on a monster")
    p.add_argument("--id", required=True, dest="monster_id")
    p.add_argument("--item", required=True, dest="item_id")
    p.add_argument("--chance", type=float, default=0.25, help="Drop chance 0.0..1.0")
    p.add_argument("--min", type=int, default=1, dest="min_count")
    p.add_argument("--max", type=int, default=1, dest="max_count")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = bal_sub.add_parser("drop-remove", help="Remove a loot drop item from a monster")
    p.add_argument("--id", required=True, dest="monster_id")
    p.add_argument("--item", required=True, dest="item_id")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = bal_sub.add_parser("drop-set", help="Replace a monster's entire drop_table from JSON array")
    p.add_argument("--id", required=True, dest="monster_id")
    p.add_argument("--json-data", required=True, dest="drop_json")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = bal_sub.add_parser("quests", help="List quest rewards (EXP, gold, item) grouped by map and main/sub kind")
    p.add_argument("--map", default="all", dest="map_id")
    p.add_argument("--kind", default="all", choices=["all", "main", "sub"])
    p.add_argument("--json", action="store_true", dest="as_json")

    p = bal_sub.add_parser("quest-set", help="Set EXP, gold, and/or reward item for a quest")
    p.add_argument("--id", required=True, dest="quest_id")
    p.add_argument("--exp", type=int, default=None, dest="exp_reward")
    p.add_argument("--gold", type=int, default=None, dest="gold_reward")
    p.add_argument("--item", default=None, dest="reward_item_id")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = bal_sub.add_parser("quest-scale", help="Uniformly scale quest EXP/gold rewards by map and/or main/sub kind")
    p.add_argument("--exp-mult", type=float, default=None, dest="exp_mult")
    p.add_argument("--gold-mult", type=float, default=None, dest="gold_mult")
    p.add_argument("--map", default="all", dest="map_id")
    p.add_argument("--kind", default="all", choices=["all", "main", "sub"])
    p.add_argument("--round-to", type=int, default=5, dest="round_to")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = bal_sub.add_parser("exp-curve", help="Simulate cumulative expected EXP & player level across ordered maps (main + sub + n_i monster kills)")
    p.add_argument("--default-kills", type=int, default=8, dest="default_kills", help="Default monster kill count n_i per combat map")
    p.add_argument("--kills-json", default=None, dest="kills_json", help="Optional JSON object overriding n_i per map, e.g. '{\"map_hanyang\":5,\"map_pocheon\":12}'")
    p.add_argument("--no-boss", action="store_true", dest="no_boss")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = bal_sub.add_parser("auto-sync", help="Align all regions' expected_level and scale all 20 monsters with archetypes")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = bt_sub.add_parser("add-node", help="Append a BT node under parent path (e.g. 'root' or '0.1')")
    p.add_argument("--id", required=True, dest="boss_id")
    p.add_argument("--parent", default="root", dest="parent_path")
    p.add_argument("--json-data", required=True, dest="json_data")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = bt_sub.add_parser("validate", help="Validate all boss behavior trees and atomic action IDs")
    p.add_argument("--json", action="store_true", dest="as_json")

    # --- 14. AUDIO / BGM RESOURCE MANAGER (data/audio.json + assets/music/) ---
    p_aud = sub.add_parser("audio", help="Manage audio/BGM resources (Korean title, ASCII filename, targets, notes)")
    aud_sub = p_aud.add_subparsers(dest="subcmd", required=True)

    p = aud_sub.add_parser("list", help="List registered audio/BGM resources")
    p.add_argument("--category", default="all", choices=["all"] + list(AUDIO_CATEGORIES.keys()))
    p.add_argument("--target-type", default="all", choices=["all"] + list(AUDIO_TARGET_TYPES.keys()), dest="target_type")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = aud_sub.add_parser("show", help="Show full metadata for a single audio resource")
    p.add_argument("--id", required=True, dest="audio_id")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = aud_sub.add_parser("targets", help="List available target IDs for map/boss/state BGM assignment")
    p.add_argument("--type", required=True, choices=list(AUDIO_TARGET_TYPES.keys()), dest="target_type")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = aud_sub.add_parser("upload", help="Copy an audio file into assets/music/<category>/ with ASCII filename and register in data/audio.json")
    p.add_argument("--file", required=True, dest="source_file")
    p.add_argument("--category", default="bgm", choices=list(AUDIO_CATEGORIES.keys()))
    p.add_argument("--name", required=True, dest="korean_name", help="Korean track title (한글 곡명)")
    p.add_argument("--filename", required=True, dest="english_filename", help="Saved ASCII English filename, e.g. bgm_town.ogg")
    p.add_argument("--id", default=None, dest="audio_id")
    p.add_argument("--target-type", default="unassigned", choices=list(AUDIO_TARGET_TYPES.keys()), dest="target_type")
    p.add_argument("--targets", default="", dest="target_ids", help="Comma-separated target IDs (e.g. town,map_hanyang)")
    p.add_argument("--desc", default="", dest="description", help="Reference description / mood notes")
    p.add_argument("--volume", type=float, default=0.8)
    p.add_argument("--loop", dest="loop", action="store_true", default=None)
    p.add_argument("--no-loop", dest="loop", action="store_false")
    p.add_argument("--overwrite", action="store_true")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = aud_sub.add_parser("register", help="Register an existing file under assets/music/ into data/audio.json (optionally renaming to English)")
    p.add_argument("--path", required=True, dest="rel_path", help="Workspace-relative path under assets/music/")
    p.add_argument("--category", default=None, choices=list(AUDIO_CATEGORIES.keys()))
    p.add_argument("--name", required=True, dest="korean_name", help="Korean track title (한글 곡명)")
    p.add_argument("--filename", default=None, dest="english_filename", help="Optional ASCII English filename to rename to")
    p.add_argument("--id", default=None, dest="audio_id")
    p.add_argument("--target-type", default="unassigned", choices=list(AUDIO_TARGET_TYPES.keys()), dest="target_type")
    p.add_argument("--targets", default="", dest="target_ids")
    p.add_argument("--desc", default="", dest="description")
    p.add_argument("--volume", type=float, default=0.8)
    p.add_argument("--loop", dest="loop", action="store_true", default=None)
    p.add_argument("--no-loop", dest="loop", action="store_false")
    p.add_argument("--overwrite", action="store_true")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = aud_sub.add_parser("update", help="Update audio metadata (Korean title, ASCII filename + file rename, target, description)")
    p.add_argument("--id", required=True, dest="audio_id")
    p.add_argument("--category", default=None, choices=list(AUDIO_CATEGORIES.keys()))
    p.add_argument("--name", default=None, dest="korean_name")
    p.add_argument("--filename", default=None, dest="english_filename")
    p.add_argument("--no-rename-file", action="store_true", dest="no_rename_file")
    p.add_argument("--target-type", default=None, choices=list(AUDIO_TARGET_TYPES.keys()), dest="target_type")
    p.add_argument("--targets", default=None, dest="target_ids")
    p.add_argument("--desc", default=None, dest="description")
    p.add_argument("--volume", type=float, default=None)
    p.add_argument("--loop", dest="loop", action="store_true", default=None)
    p.add_argument("--no-loop", dest="loop", action="store_false")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = aud_sub.add_parser("delete", help="Remove an audio resource entry from data/audio.json")
    p.add_argument("--id", required=True, dest="audio_id")
    p.add_argument("--delete-file", action="store_true", dest="delete_file")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = aud_sub.add_parser("scan", help="Scan assets/music/ for audio files not yet registered in data/audio.json")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = aud_sub.add_parser("verify", help="Verify all audio resources (ASCII filenames, disk presence, valid targets)")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = aud_sub.add_parser("rule-list", help="List dynamic state BGM routing rules (priority order)")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = aud_sub.add_parser("rule-set", help="Create or update a dynamic state BGM routing rule (swap track, transition time, condition)")
    p.add_argument("--id", required=True, dest="rule_id")
    p.add_argument("--track", default=None, dest="track_id", help="Track ID from data/audio.json (or empty string '' for silence)")
    p.add_argument("--label", default=None)
    p.add_argument("--condition", default=None, choices=list(AUDIO_ROUTING_CONDITIONS.keys()))
    p.add_argument("--priority", type=int, default=None)
    p.add_argument("--screen", default=None, choices=list(AUDIO_ROUTING_SCREENS))
    p.add_argument("--maps", default=None, dest="map_ids", help="Comma-separated map IDs (empty = any map)")
    p.add_argument("--world-flag", default=None, dest="world_flag")
    p.add_argument("--target-monster", default=None, dest="target_monster_id")
    p.add_argument("--transition", type=float, default=None, dest="transition_sec", help="Transition seconds (0.0 = instant zero-delay cut)")
    p.add_argument("--enable", dest="enabled", action="store_true", default=None)
    p.add_argument("--disable", dest="enabled", action="store_false")
    p.add_argument("--desc", default=None, dest="description")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = aud_sub.add_parser("rule-delete", help="Delete a dynamic state BGM routing rule")
    p.add_argument("--id", required=True, dest="rule_id")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = aud_sub.add_parser("export-contract", help="Export latest audio_context.json snapshot into contracts/audio/ for external audio generator projects")
    p.add_argument("--out-dir", default="contracts/audio", dest="out_dir")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = aud_sub.add_parser("bridge-show", help="Show local GameAudioForge peer inbox/outbox bridge configuration (.audio_bridge.json)")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = aud_sub.add_parser("bridge-set", help="Configure local GameAudioForge inbox folder path (.audio_bridge.json, .gitignore)")
    p.add_argument("--peer-dir", default=None, dest="peer_inbox_dir", help="GameAudioForge folder where gaf_batch_v1 JSON files will be written")
    p.add_argument("--local-inbox", default=None, dest="local_inbox_dir", help="Local inbox directory inside this game project (default: audio_inbox)")
    p.add_argument("--model-id", default=None, dest="default_model_id")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = aud_sub.add_parser("req-list", help="List queued audio generation requests (data/audio_requests.json)")
    p.add_argument("--status", default="all", choices=["all", "pending", "sent", "completed"])
    p.add_argument("--json", action="store_true", dest="as_json")

    p = aud_sub.add_parser("req-add", help="Queue an audio generation request for GameAudioForge (gaf_batch_v1 compatible)")
    p.add_argument("--id", required=True, dest="job_id")
    p.add_argument("--name", required=True, help="Korean title (한글 곡명/효과음명)")
    p.add_argument("--category", default="bgm", choices=["bgm", "sfx", "ui", "ambience"])
    p.add_argument("--prompt", required=True, help="English Stable Audio prompt")
    p.add_argument("--duration", type=float, default=None, dest="duration_sec")
    p.add_argument("--bpm", type=int, default=None)
    p.add_argument("--volume", type=float, default=None)
    p.add_argument("--loop", dest="loop", action="store_true", default=None)
    p.add_argument("--no-loop", dest="loop", action="store_false")
    p.add_argument("--crossfade", type=float, default=None, dest="crossfade_sec")
    p.add_argument("--variant-of", default=None, dest="variant_of")
    p.add_argument("--pitch-min", type=float, default=None, dest="pitch_min")
    p.add_argument("--pitch-max", type=float, default=None, dest="pitch_max")
    p.add_argument("--cooldown", type=float, default=None, dest="cooldown_sec")
    p.add_argument("--max-voices", type=int, default=None, dest="max_voices")
    p.add_argument("--lufs", type=float, default=None, dest="target_lufs")
    p.add_argument("--seed", type=int, default=None)
    p.add_argument("--steps", type=int, default=None)
    p.add_argument("--cfg-scale", type=float, default=None, dest="cfg_scale")
    p.add_argument("--target-type", default="unassigned", choices=list(AUDIO_TARGET_TYPES.keys()), dest="target_type")
    p.add_argument("--targets", default="", dest="target_ids")
    p.add_argument("--notes", default="")
    p.add_argument("--overwrite", action="store_true")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = aud_sub.add_parser("req-delete", help="Delete a queued audio request from data/audio_requests.json")
    p.add_argument("--id", required=True, dest="req_id", help="AUD-XXX or job ID")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = aud_sub.add_parser("req-export-gaf", help="Export audio requests as GameAudioForge `gaf_batch_v1` JSON (to --out or configured peer_dir)")
    p.add_argument("--out", default=None, dest="out_path", help="Output JSON file or GameAudioForge inbox directory")
    p.add_argument("--model-id", default=None, dest="model_id")
    p.add_argument("--status", default="pending", choices=["all", "pending", "sent"])
    p.add_argument("--ids", default=None, dest="request_ids", help="Comma-separated AUD-XXX or job IDs")
    p.add_argument("--mark-sent", action="store_true", dest="mark_sent")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = aud_sub.add_parser("import-bundle", help="Validate & batch-import GameAudioForge (`jangbaek_audio_v1`/`gaf_batch_v1`) or `export_tracks.json` bundle")
    p.add_argument("--dir", required=True, dest="bundle_dir", help="Bundle folder (auto-detects data/audio.json, export_tracks.json, or audio.json)")
    p.add_argument("--manifest", default="auto", dest="manifest_file", help="Optional explicit manifest path (default: auto-detect)")
    p.add_argument("--overwrite", action="store_true")
    p.add_argument("--dry-run", action="store_true", dest="dry_run")
    p.add_argument("--no-refresh-contract", action="store_true", dest="no_refresh_contract")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = aud_sub.add_parser("inbox-list", help="List pending GameAudioForge export bundles waiting in audio_inbox/")
    p.add_argument("--json", action="store_true", dest="as_json")

    p = aud_sub.add_parser("inbox-import", help="Import pending bundles from audio_inbox/ into assets/music/ & data/audio.json and archive them")
    p.add_argument("--batch", default=None, help="Optional specific batch folder name in audio_inbox/")
    p.add_argument("--overwrite", action="store_true")
    p.add_argument("--dry-run", action="store_true", dest="dry_run")
    p.add_argument("--no-archive", action="store_true", dest="no_archive")
    p.add_argument("--json", action="store_true", dest="as_json")

    return parser


def main(argv=None) -> int:
    _configure_utf8_io()
    parser = build_parser()
    args = parser.parse_args(argv)
    core = DesignerCore(args.root)
    as_json = bool(getattr(args, "as_json", False))

    # Default with no subcommand -> launch UI
    if args.command is None or args.command == "ui":
        from designer_ui import DesignerApp, launch_gui
        if getattr(args, "self_test", False):
            app = DesignerApp(core)
            app.withdraw()
            app.update_idletasks()
            tabs = [app.notebook.tab(i, "text").strip() for i in range(app.notebook.index("end"))]
            app.destroy()
            print(json.dumps({"ui_self_test": "PASS", "tabs": tabs}, ensure_ascii=False))
            return 0
        return launch_gui(core)

    try:
        if args.command == "validate":
            res = core.validate_all_docs()
            _emit(res, as_json, lambda d: print(
                f"[VALIDATE] {'PASS' if d['ok'] else 'FAIL'} (issues: {d['issue_count']})"
                + ("" if d["ok"] else "\n" + "\n".join(" - " + i for i in d["issues"]))
            ))
            return 0 if res["ok"] else 1

        # ---------- MAP ----------
        if args.command == "map":
            sc = args.subcmd
            if sc == "list":
                data = core.list_maps()
                _emit(data, as_json, lambda rows: [
                    print(f"{r['id']:12s} | {r['name']:16s} | {r['type']:5s} | {r['width']}x{r['height']} | {r['txt_path']}")
                    for r in rows
                ])
            elif sc == "show":
                data = core.load_map(args.map_id)
                def _show(d):
                    print(f"Map: {d['meta']['id']} ({d['meta']['name']}) | {d['width']}x{d['height']}")
                    for row in d["grid"]:
                        print(" ".join(f"{t:02d}" for t in row))
                _emit(data, as_json, _show)
            elif sc == "create":
                res = core.create_map(
                    args.map_id, args.name, args.map_type, args.width, args.height,
                    args.fill_tile, args.border_tile
                )
                _emit(res, as_json)
            elif sc == "delete":
                res = core.delete_map(args.map_id, remove_txt=not args.keep_txt)
                _emit(res, as_json)
            elif sc == "set-tile":
                res = core.set_map_tile(args.map_id, args.x, args.y, args.tile)
                _emit(res, as_json)
            elif sc == "fill":
                res = core.fill_map_rect(args.map_id, args.x0, args.y0, args.x1, args.y1, args.tile)
                _emit(res, as_json)
            elif sc == "rect":
                res = core.place_map_rect(
                    map_id=args.map_id,
                    tile_id=args.tile,
                    x=args.x,
                    y=args.y,
                    w=args.w,
                    h=args.h,
                    anchor=args.anchor,
                    outline=bool(args.outline),
                    thickness=args.thickness,
                    symmetry=args.symmetry,
                )
                _emit(res, as_json)
            elif sc == "line":
                res = core.place_map_line(
                    map_id=args.map_id,
                    tile_id=args.tile,
                    x0=args.x0,
                    y0=args.y0,
                    x1=args.x1,
                    y1=args.y1,
                    thickness=args.thickness,
                    symmetry=args.symmetry,
                )
                _emit(res, as_json)
            elif sc == "curve":
                params: dict[str, Any] = {
                    "axis": args.axis,
                    "fill_side": args.fill_side,
                    "filled": bool(args.filled),
                }
                for key in ("start", "end", "a", "b", "x0", "h", "k", "amp", "period", "phase", "cx", "cy", "rx", "ry"):
                    val = getattr(args, key, None)
                    if val is not None:
                        params[key] = val
                res = core.place_map_curve(
                    map_id=args.map_id,
                    tile_id=args.tile,
                    func_type=args.func_type,
                    params=params,
                    thickness=args.thickness,
                    symmetry=args.symmetry,
                )
                _emit(res, as_json)
            elif sc == "replace":
                rect_tuple = None
                if args.rect:
                    parts = [int(p.strip()) for p in args.rect.split(",")]
                    if len(parts) != 4:
                        raise ValueError("--rect must be x0,y0,x1,y1")
                    rect_tuple = (parts[0], parts[1], parts[2], parts[3])
                res = core.replace_map_tiles(args.map_id, args.from_tile, args.to_tile, rect=rect_tuple)
                _emit(res, as_json)
            elif sc == "scatter":
                res = core.scatter_map_tiles(
                    map_id=args.map_id,
                    tile_id=args.tile,
                    x0=args.x0,
                    y0=args.y0,
                    x1=args.x1,
                    y1=args.y1,
                    density=args.density,
                    only_on_tile=args.only_on_tile,
                    seed=args.seed,
                )
                _emit(res, as_json)
            elif sc == "flood-fill":
                m = core.load_map(args.map_id)
                changed = DesignerCore.flood_fill_grid(m["grid"], args.x, args.y, args.tile)
                core.save_map_grid(args.map_id, m["grid"], m["comments"])
                _emit({"map_id": args.map_id, "changed": changed, "tile": args.tile}, as_json)
            elif sc == "resize":
                res = core.resize_map(args.map_id, args.width, args.height, args.fill_tile)
                _emit(res, as_json)
            elif sc == "validate":
                res = core.validate_maps()
                _emit(res, as_json)
                return 0 if res["ok"] else 1
            return 0

        # ---------- ART ----------
        if args.command == "art":
            sc = args.subcmd
            if sc == "list":
                data = core.list_art_mappings()
                if args.category != "all":
                    data = [e for e in data if e["category"] == args.category]
                _emit(data, as_json, lambda rows: [
                    print(f"{r['art_id']:4d} | {r['category']:10s} | {r['size']:8s} | {'OK' if r['exists'] else 'MISS':4s} | {r['path']}")
                    for r in rows
                ])
            elif sc == "upload":
                res = core.upload_art_resource(
                    source_file=args.source_file,
                    category=args.category,
                    art_id=args.art_id,
                    target_name=args.target_name,
                    resize=args.resize,
                    concept=args.concept,
                    fulfill_request_id=args.fulfill_request,
                    overwrite=args.overwrite,
                )
                _emit(res, as_json)
            elif sc == "remove":
                res = core.remove_art_mapping(args.art_id, delete_file=args.delete_file)
                _emit(res, as_json)
            elif sc == "verify":
                res = core.verify_art_resources()
                _emit(res, as_json)
                return 0 if res["ok"] else 1
            return 0

        # ---------- ART REQUESTS ----------
        if args.command == "art-req":
            sc = args.subcmd
            if sc == "list":
                data = core.list_art_requests(status=args.status)
                _emit(data, as_json, lambda rows: (
                    print("(항목 없음)") if not rows else [
                        print(f"{r['request_id']} | {r['status']:9s} | {r['category']:10s} | ID:{str(r['suggested_art_id']):4s} | {r['title']} — {r['prompt']}")
                        for r in rows
                    ]
                ))
            elif sc == "add":
                res = core.add_art_request(
                    title=args.title, prompt=args.prompt, category=args.category,
                    size=args.size, suggested_art_id=args.suggested_art_id,
                    target_path=args.target_path, notes=args.notes,
                )
                _emit(res, as_json)
            elif sc == "update":
                updates = {}
                for k in ("title", "prompt", "category", "size", "status", "notes"):
                    v = getattr(args, k, None)
                    if v is not None:
                        updates[k] = v
                res = core.update_art_request(args.request_id, updates)
                _emit(res, as_json)
            elif sc == "fulfill":
                res = core.fulfill_art_request(args.request_id, args.art_id, args.final_path)
                _emit(res, as_json)
            elif sc == "delete":
                res = core.delete_art_request(args.request_id)
                _emit(res, as_json)
            elif sc == "providers":
                rows = core.list_art_gen_providers()
                _emit(rows, as_json, lambda items: [
                    print(f"{p['provider']:14s} | key={'OK' if (p['has_key'] or not p['requires_key']) else 'MISS':4s} | model={p['default_model']:26s} | {p['label']}")
                    for p in items
                ])
            elif sc == "generate":
                cfg = core.load_art_gen_config()
                provider = args.provider or cfg.get("provider", "gemini_image")
                model = args.model or (cfg.get("model", "") if provider == cfg.get("provider") else "")
                endpoint = args.endpoint or (cfg.get("endpoint", "") if provider == cfg.get("provider") else "")
                req_ids = None
                if args.request_id:
                    req_ids = [tok.strip() for tok in args.request_id.split(",") if tok.strip()]
                elif not args.all_pending:
                    # Default to all pending if neither --id nor --all-pending is passed
                    req_ids = None
                cb = None if as_json else (lambda msg, c, t: print(f"[{c}/{t}] {msg}", flush=True))
                res = core.generate_pending_art_requests(
                    request_ids=req_ids,
                    provider=provider,
                    model=model,
                    api_key=args.api_key,
                    endpoint=endpoint,
                    variants=args.variants,
                    remove_bg=not args.no_remove_bg,
                    extra_style=args.extra_style,
                    progress_callback=cb,
                )
                _emit(res, as_json)
                return 0 if res["ok"] else 1
            return 0

        # ---------- DESIGN DOC (JSON) ----------
        if args.command == "doc":
            sc = args.subcmd
            if sc == "list":
                data = core.list_design_docs()
                _emit(data, as_json, lambda rows: [
                    print(f"{r['doc']:10s} | {r['count']:3d} entries | {r['file']:20s} | {r['label']}")
                    for r in rows
                ])
            elif sc == "search":
                hits = core.search_design_docs(args.query, doc_key=args.doc)
                _emit(hits, as_json, lambda rows: (
                    print("(검색 결과 없음)") if not rows else [
                        print(f"[{r['doc']}] {r['label']}  (fields: {', '.join(r['matched_fields'])})")
                        for r in rows
                    ]
                ))
            elif sc == "get":
                data = core.get_doc_record(args.doc, args.record_id)
                _emit(data, True)
            elif sc == "set":
                updates = {}
                coerce = True
                if args.patch_json:
                    updates = json.loads(args.patch_json)
                    coerce = False
                elif args.field is not None and args.value is not None:
                    updates = {args.field: args.value}
                    coerce = True
                else:
                    raise ValueError("Provide either (--field and --value) or --patch-json")
                res = core.update_doc_record(args.doc, args.record_id, updates, coerce=coerce)
                _emit(res, as_json)
            elif sc == "add":
                rec = json.loads(args.json_data)
                res = core.add_doc_record(args.doc, rec)
                _emit(res, as_json)
            elif sc == "delete":
                res = core.delete_doc_record(args.doc, args.record_id)
                _emit(res, as_json)
            elif sc == "validate":
                res = core.validate_all_docs()
                _emit(res, as_json)
                return 0 if res["ok"] else 1
            return 0

        # ---------- LOBBY SCREEN ----------
        if args.command == "lobby":
            sc = args.subcmd
            if sc == "show":
                data = core.get_lobby_layout()
                def _show_lob(d):
                    lob = d["lobby"]
                    print(f"Lobby Canvas: {d['reference_width']}x{d['reference_height']} | BG: {lob.get('bg_top_color')} -> {lob.get('bg_bottom_color')}")
                    for e in lob.get("elements", []):
                        print(f"  {e['id']:16s} | {e['type']:10s} | vis={str(e.get('visible',True)):5s} | ({e['x']},{e['y']}) {e['width']}x{e['height']} | {e.get('label','')}")
                _emit(data, as_json, _show_lob)
            elif sc == "set-bg":
                res = core.update_lobby_bg(args.top, args.bottom)
                _emit(res, as_json)
            elif sc == "set":
                updates = json.loads(args.patch_json) if args.patch_json else {}
                for k in ("x", "y", "width", "height", "visible", "art_id", "font_size", "text_key", "text", "align", "color", "bg_color", "hover_color", "border_color"):
                    v = getattr(args, k, None)
                    if v is not None:
                        updates[k] = v
                res = core.update_lobby_element(args.elem_id, updates)
                _emit(res, as_json)
            elif sc == "add":
                res = core.add_lobby_element(json.loads(args.json_data))
                _emit(res, as_json)
            elif sc == "delete":
                res = core.delete_lobby_element(args.elem_id)
                _emit(res, as_json)
            elif sc == "reset":
                res = core.reset_lobby_layout()
                _emit(res, as_json)
            return 0

        # ---------- IN-PLAY UI (HUD) ----------
        if args.command == "ui-hud":
            sc = args.subcmd
            if sc == "list":
                data = core.get_hud_layout()
                _emit(data, as_json, lambda d: [
                    print(f"{w['id']:18s} | {w.get('group','hud'):5s} | vis={str(w.get('visible',True)):5s} | ({w['x']:4d},{w['y']:4d}) {w['width']:3d}x{w['height']:3d} | {w.get('label','')}")
                    for w in d["widgets"]
                ])
            elif sc == "get":
                _emit(core.get_hud_widget(args.widget_id), True)
            elif sc == "set":
                updates = json.loads(args.patch_json) if args.patch_json else {}
                for k in ("x", "y", "width", "height", "visible", "cell_size", "bg_color", "border_color", "accent_color"):
                    v = getattr(args, k, None)
                    if v is not None:
                        updates[k] = v
                res = core.update_hud_widget(args.widget_id, updates)
                _emit(res, as_json)
            elif sc == "reset":
                res = core.reset_hud_layout()
                _emit(res, as_json)
            elif sc == "validate":
                res = core.validate_ui_layout()
                _emit(res, as_json)
                return 0 if res["ok"] else 1
            return 0

        # ---------- SKILL PIPELINE ----------
        if args.command == "skill":
            sc = args.subcmd
            if sc == "effects":
                data = core.list_effect_types()
                _emit(data, as_json, lambda rows: [
                    print(f"{r['type']:18s} | child={str(r['child_branch'] or '-'):10s} | {r['label']} — {r['description']}")
                    for r in rows
                ])
            elif sc == "config":
                if any(v is not None for v in (args.default_slots, args.max_slots, args.expand_cost, args.default_equipped, args.default_gyeonggong)):
                    deq = [s.strip() for s in args.default_equipped.split(",") if s.strip()] if args.default_equipped is not None else None
                    res = core.update_skill_config(args.default_slots, args.max_slots, args.expand_cost, deq, args.default_gyeonggong)
                else:
                    res = core.get_skill_config()
                _emit(res, as_json)
            elif sc == "list":
                data = core.list_skills()
                _emit(data, as_json, lambda rows: [
                    print(f"{r['id']:18s} | {r['name']:14s} | {r['cost_type']}:{r['cost_amount']:<3d} | CD {r['cooldown']:4.1f}s | Lv.{r['unlock_level']} | {r['pipeline']}")
                    for r in rows
                ])
            elif sc == "show":
                sk = core.get_skill(args.skill_id)
                def _show_skill(s):
                    print(f"[{s['id']}] {s['name']} | {s.get('cost_type','none')}:{s.get('cost_amount',0)} | CD {s.get('cooldown',0)}s | Lv.{s.get('unlock_level',1)}")
                    print(f"  설명: {s.get('description','')}")
                    def _print_tree(efs, prefix="", indent="  "):
                        for idx, ef in enumerate(efs):
                            path = f"{prefix}{idx}"
                            summary = ", ".join(f"{k}={v}" for k, v in ef.items() if k not in ("type", "on_hit", "on_explode"))
                            print(f"{indent}[{path}] {ef.get('type')} ({summary})")
                            if isinstance(ef.get("on_hit"), list) and ef["on_hit"]:
                                print(f"{indent}  ↳ on_hit:")
                                _print_tree(ef["on_hit"], f"{path}.on_hit.", indent + "    ")
                            if isinstance(ef.get("on_explode"), list) and ef["on_explode"]:
                                print(f"{indent}  ↳ on_explode:")
                                _print_tree(ef["on_explode"], f"{path}.on_explode.", indent + "    ")
                    _print_tree(s.get("effects", []))
                _emit(sk, as_json, _show_skill)
            elif sc == "create":
                efs = json.loads(args.effects_json) if args.effects_json else []
                pbonus = json.loads(args.passive_bonus_json) if args.passive_bonus_json else None
                costs_list = json.loads(args.costs_json) if args.costs_json else None
                halo_col = [int(x.strip()) for x in args.cast_halo_color.split(",")] if args.cast_halo_color else None
                glyph_col = [int(x.strip()) for x in args.cast_glyph_color.split(",")] if args.cast_glyph_color else None
                res = core.create_skill(
                    args.skill_id, args.name, args.description, args.icon_art_id,
                    args.cost_type, args.cost_amount, args.cooldown, args.unlock_level, efs,
                    school=args.school, kind=args.kind, passive_trigger=args.passive_trigger,
                    passive_threshold=args.passive_threshold, passive_bonus_stats=pbonus,
                    cast_glyph=args.cast_glyph, cast_halo_color=halo_col,
                    cast_glyph_color=glyph_col, cast_halo_duration=args.cast_halo_duration,
                    costs=costs_list, cast_time=args.cast_time, cast_anim=args.cast_anim,
                    cast_fx_style=args.cast_fx_style,
                )
                _emit(res, as_json)
            elif sc == "duplicate":
                res = core.duplicate_skill(args.skill_id, args.new_id, args.name)
                _emit(res, as_json)
            elif sc == "set-meta":
                updates = {}
                for k in ("name", "school", "kind", "passive_trigger", "passive_threshold", "description", "icon_art_id", "cost_type", "cost_amount", "cast_time", "cast_anim", "cast_fx_style", "cooldown", "unlock_level", "cast_glyph", "cast_halo_duration"):
                    v = getattr(args, k, None)
                    if v is not None:
                        updates[k] = v
                if args.costs_json is not None:
                    updates["costs"] = json.loads(args.costs_json)
                if args.cast_halo_color is not None:
                    updates["cast_halo_color"] = [int(x.strip()) for x in args.cast_halo_color.split(",")]
                if args.cast_glyph_color is not None:
                    updates["cast_glyph_color"] = [int(x.strip()) for x in args.cast_glyph_color.split(",")]
                if args.passive_bonus_json is not None:
                    updates["passive_bonus_stats"] = json.loads(args.passive_bonus_json)
                res = core.update_skill_meta(args.skill_id, updates)
                _emit(res, as_json)
            elif sc == "delete":
                res = core.delete_skill(args.skill_id)
                _emit(res, as_json)
            elif sc == "add-effect":
                params = json.loads(args.params_json) if args.params_json else {}
                res = core.add_skill_effect(args.skill_id, args.effect_type, params, args.parent_path, args.branch, args.index)
                _emit(res, as_json)
            elif sc == "set-effect":
                updates = json.loads(args.params_json) if args.params_json else {}
                if args.field is not None and args.value is not None:
                    updates[args.field] = args.value
                if not updates:
                    raise ValueError("Provide either (--field and --value) or --params-json")
                res = core.update_skill_effect(args.skill_id, args.node_path, updates)
                _emit(res, as_json)
            elif sc == "remove-effect":
                res = core.remove_skill_effect(args.skill_id, args.node_path)
                _emit(res, as_json)
            elif sc == "move-effect":
                res = core.move_skill_effect(args.skill_id, args.node_path, args.direction)
                _emit(res, as_json)
            elif sc == "validate":
                res = core.validate_skills()
                _emit(res, as_json)
                return 0 if res["ok"] else 1
            return 0

        # ---------- ROLE-SCOPED MARKDOWN DOCS ----------
        if args.command == "docs":
            sc = args.subcmd

            def _load_text_arg(inline_val, file_path, label: str) -> str:
                if file_path is not None:
                    return Path(file_path).read_text(encoding="utf-8")
                if inline_val is not None:
                    return inline_val
                raise ValueError(f"Provide either --{label} or --{label}-file")

            if sc == "list":
                data = core.list_role_docs(args.role)
                _emit(data, as_json, lambda rows: (
                    print("(문서 없음)") if not rows else [
                        print(f"{r['role']:8s} | {r['file']:24s} | {r['lines']:4d} lines | {r['title']}")
                        for r in rows
                    ]
                ))
            elif sc == "read":
                res = core.read_role_doc(args.role, args.doc_file, args.start_line, args.end_line)
                _emit(res, as_json, lambda r: print(r["content"]))
            elif sc == "write":
                content = _load_text_arg(args.content, args.content_file, "content")
                res = core.write_role_doc(args.role, args.doc_file, content, create=args.create)
                _emit(res, as_json)
            elif sc == "replace":
                target_txt = _load_text_arg(args.target, args.target_file, "target")
                repl_txt = _load_text_arg(args.replacement, args.replacement_file, "replacement")
                res = core.replace_in_role_doc(args.role, args.doc_file, target_txt, repl_txt, replace_all=args.replace_all)
                _emit(res, as_json)
            elif sc == "set-section":
                body = _load_text_arg(args.content, args.content_file, "content")
                res = core.set_role_doc_section(args.role, args.doc_file, args.heading, body)
                _emit(res, as_json)
            elif sc == "append":
                content = _load_text_arg(args.content, args.content_file, "content")
                res = core.append_to_role_doc(args.role, args.doc_file, content)
                _emit(res, as_json)
            elif sc == "delete":
                res = core.delete_role_doc(args.role, args.doc_file)
                _emit(res, as_json)
            return 0

        # ---------- ART STAGING & REVIEW WORKFLOW ----------
        if args.command == "art-stage":
            sc = args.subcmd
            if sc == "create":
                res = core.create_art_stage_session(
                    args.session_id,
                    args.category,
                    art_id=args.art_id,
                    target_name=args.target_name,
                    target_size=args.target_size,
                    concept=args.concept,
                    fulfill_request_id=args.fulfill_request,
                    prompt=args.prompt,
                    notes=args.notes,
                )
                _emit(res, as_json)
            elif sc == "add":
                res = core.add_art_stage_candidate(
                    args.session_id,
                    args.source_file,
                    label=args.label,
                    prompt=args.prompt,
                    notes=args.notes,
                    resize=args.resize,
                )
                _emit(res, as_json)
            elif sc == "feedback":
                res = core.add_art_stage_feedback(args.session_id, args.text)
                _emit(res, as_json)
            elif sc == "preview":
                res = core.rebuild_art_stage_preview(args.session_id)
                _emit(res, as_json)
            elif sc == "list":
                data = core.list_art_stage_sessions(args.status)
                _emit(data, as_json, lambda rows: (
                    print("(검토 세션 없음)") if not rows else [
                        print(
                            f"{r['session_id']:24s} | {r['status']:9s} | {r['category']:10s} | "
                            f"id={str(r['art_id'] if r['art_id'] is not None else 'auto'):4s} | "
                            f"cands={r['candidate_count']} | approved={r['approved_candidate'] or '-'}"
                        )
                        for r in rows
                    ]
                ))
            elif sc == "show":
                data = core.get_art_stage_session(args.session_id)
                def _show_stage(d):
                    print(f"Session: {d['session_id']} [{d['status']}] | {d['category']} | art_id={d.get('art_id')} | target={d.get('target_name')} ({d.get('target_size')})")
                    if d.get("preview_path"):
                        print(f"  Preview: {d['preview_path']}")
                    for c in d.get("candidates", []):
                        mark = " *APPROVED*" if d.get("approved_candidate") == c["label"] else ""
                        print(f"  - {c['label']:8s} ({c['size']}) -> {c['path']}{mark}")
                        if c.get("prompt"):
                            print(f"      prompt: {c['prompt']}")
                    if d.get("feedback_log"):
                        print("  Feedback:")
                        for fb in d["feedback_log"]:
                            print(f"    [{fb['timestamp']}] {fb['text']}")
                _emit(data, as_json, _show_stage)
            elif sc == "decide":
                if args.hold:
                    res = core.set_art_stage_decision(args.session_id, "hold", [], note=args.note)
                elif args.reset:
                    res = core.set_art_stage_decision(args.session_id, "pending", [], note=args.note)
                elif args.select:
                    labels = [x.strip() for x in args.select.split(",") if x.strip()]
                    res = core.set_art_stage_decision(args.session_id, "select", labels, note=args.note)
                else:
                    raise ValueError("Specify one of --select <labels>, --hold, or --reset")
                _emit(res, as_json)
            elif sc == "decisions":
                data = core.get_art_stage_decisions(args.status)
                _emit(data, as_json, lambda d: print(d["summary_text"]))
            elif sc == "apply-decisions":
                sids = [x.strip() for x in args.sessions.split(",") if x.strip()] if args.sessions else None
                res = core.apply_art_stage_decisions(session_ids=sids, overwrite=args.overwrite)
                _emit(res, as_json)
            elif sc == "approve":
                labels = [x.strip() for x in args.candidate.split(",") if x.strip()]
                if len(labels) > 1:
                    res = core.approve_art_stage_multi(
                        args.session_id,
                        labels,
                        overwrite=args.overwrite,
                        cleanup=args.cleanup,
                    )
                else:
                    res = core.approve_art_stage_candidate(
                        args.session_id,
                        labels[0],
                        overwrite=args.overwrite,
                        art_id=args.art_id,
                        target_name=args.target_name,
                        concept=args.concept,
                        fulfill_request_id=args.fulfill_request,
                        resize=args.resize,
                        cleanup=args.cleanup,
                    )
                _emit(res, as_json)
            elif sc == "discard":
                res = core.discard_art_stage_session(args.session_id, delete_files=not args.keep_files)
                _emit(res, as_json)
            elif sc == "clean":
                res = core.clean_art_stage_sessions(args.status)
                _emit(res, as_json)
            return 0

        # ---------- WEAPON HAND-SOCKET EDITOR ----------
        if args.command == "socket":
            sc = args.subcmd
            if sc == "list":
                data = core.list_weapon_socket_sheets()
                _emit(data, as_json, lambda rows: [
                    print(f"Art {r['art_id']:4d} | {r['frame_width']}x{r['frame_height']} ({r['directions']}x{r['frames']}) | {r['name']} -> {r['path']}")
                    for r in rows
                ])
            elif sc == "get":
                sh = core.get_weapon_socket_sheet(args.art_id)
                if args.direction is not None:
                    arr = sh.get("sockets", {}).get(str(args.direction), [])
                    if args.frame is not None:
                        _emit(arr[args.frame], True)
                    else:
                        _emit(arr, True)
                else:
                    _emit(sh, True)
            elif sc == "set":
                bh = None if args.behind is None else (args.behind == "true")
                res = core.set_weapon_socket(args.art_id, args.direction, args.frame, args.x, args.y, args.angle, bh)
                _emit(res, as_json)
            elif sc == "mirror":
                res = core.mirror_weapon_sockets(args.art_id, from_right=not args.from_left)
                _emit(res, as_json)
            elif sc == "copy":
                res = core.copy_weapon_socket_sheet(args.src_art_id, args.dst_art_id)
                _emit(res, as_json)
            elif sc == "add-sheet":
                res = core.register_weapon_socket_sheet(args.art_id, args.name, args.frame_width, args.frame_height)
                _emit(res, as_json)
            elif sc == "validate":
                res = core.validate_weapon_sockets()
                _emit(res, as_json)
                return 0 if res["ok"] else 1
            return 0

        # ---------- STORY / SCENARIO DRAFT & FEEDBACK ----------
        if args.command == "story":
            sc = args.subcmd
            if sc == "list":
                rows = core.list_stories(args.status)
                _emit(rows, as_json, lambda rs: (
                    print("(등록된 시나리오 없음)") if not rs else [
                        print(f"{r['story_id']:14s} | v{r['version']} | {r['status']:8s} | ch:{r['chapter_count']} | fb:{r['open_feedback']}/{r['total_feedback']} | {r['title']}")
                        for r in rs
                    ]
                ))
            elif sc == "show":
                res = core.get_story(args.story_id)
                _emit(res, as_json)
            elif sc == "create":
                if args.json_file:
                    payload = json.loads(Path(args.json_file).read_text(encoding="utf-8"))
                elif args.json_data:
                    payload = json.loads(args.json_data)
                else:
                    raise ValueError("Provide either --json-file or --json-data")
                res = core.create_story(args.story_id, payload, status=args.status, overwrite=args.overwrite)
                _emit(res, as_json)
            elif sc == "revise":
                if args.json_file:
                    updates = json.loads(Path(args.json_file).read_text(encoding="utf-8"))
                elif args.json_data:
                    updates = json.loads(args.json_data)
                else:
                    raise ValueError("Provide either --json-file or --json-data")
                res = core.revise_story(
                    args.story_id, updates, note=args.note,
                    resolve_feedback=args.resolve_feedback, status=args.status
                )
                _emit(res, as_json)
            elif sc == "feedback":
                res = core.add_story_feedback(args.story_id, args.text, target=args.target)
                _emit(res, as_json)
            elif sc == "resolve":
                res = core.resolve_story_feedback(args.story_id, args.feedback_id, resolution=args.note)
                _emit(res, as_json)
            elif sc == "approve":
                res = core.approve_story(args.story_id, note=args.note)
                _emit(res, as_json)
            elif sc == "render":
                res = core.render_story_markdown(args.story_id)
                _emit(res, as_json)
            return 0

        # ---------- BOSS BEHAVIOR TREE (RL MDP ACTION SPACE) ----------
        if args.command == "boss-bt":
            sc = args.subcmd
            if sc == "actions":
                res = core.list_boss_actions()
                _emit(res, as_json, lambda rows: [
                    print(f"[{r['mdp_id']}] {r['action']:18s} | {r['description']}")
                    for r in rows
                ])
            elif sc == "list":
                res = core.list_boss_bts()
                _emit(res, as_json)
            elif sc == "show":
                res = core.get_boss_bt(args.boss_id)
                _emit(res, as_json)
            elif sc == "set":
                bt = json.loads(Path(args.json_file).read_text(encoding="utf-8")) if args.json_file else json.loads(args.json_data)
                res = core.set_boss_bt(args.boss_id, bt)
                _emit(res, as_json)
            elif sc == "add-node":
                res = core.add_boss_bt_node(args.boss_id, args.parent_path, json.loads(args.json_data))
                _emit(res, as_json)
            elif sc == "validate":
                res = core.validate_boss_bts()
                _emit(res, as_json)
                return 0 if res["ok"] else 1
            return 0

        # ---------- REGION & MONSTER BALANCE ENGINE ----------
        if args.command == "balance":
            sc = args.subcmd
            if sc == "summary":
                res = core.get_balance_summary()
                _emit(res, as_json, lambda d: (
                    print(f"Player Max Level: {d['player_max_level']}\n-- Regions --"),
                    [print(f"  {r['map_id']:18s} | ExpLv={r['expected_level']:2d} | AvgMonLv={r['avg_monster_level']:4.1f} | {r['name']}") for r in d["regions"]],
                    print("-- Monsters --"),
                    [print(f"  {m['id']:22s} | Lv{m['level']:2d} | {m['archetype']:8s} | HP={m['max_hp']:4d} ATK={m['atk']:3d} DEF={m['def']:2d} SPD={m['move_speed']:5.1f} CRIT={m['crit_chance']:4.1f}% EVA={m['evasion']:4.1f}%") for m in d["monsters"]],
                ))
            elif sc == "archetypes":
                res = core.list_monster_archetypes()
                _emit(res, as_json)
            elif sc == "region":
                res = core.set_region_expected_level(args.map_id, args.level, auto_scale_monsters=not args.no_scale)
                _emit(res, as_json)
            elif sc == "monster":
                res = core.set_monster_balance(
                    args.monster_id,
                    level=args.level,
                    archetype=args.archetype,
                    exp_reward=args.exp_reward,
                    gold_reward=args.gold_reward,
                    recompute_stats=not args.no_recompute,
                )
                _emit(res, as_json)
            elif sc == "drop-add":
                res = core.add_monster_drop(args.monster_id, args.item_id, args.chance, args.min_count, args.max_count)
                _emit(res, as_json)
            elif sc == "drop-remove":
                res = core.remove_monster_drop(args.monster_id, args.item_id)
                _emit(res, as_json)
            elif sc == "drop-set":
                res = core.set_monster_drop_table(args.monster_id, json.loads(args.drop_json))
                _emit(res, as_json)
            elif sc == "quests":
                rows = core.list_quest_rewards(map_id=args.map_id, kind=args.kind)
                _emit(rows, as_json, lambda rs: [
                    print(f"  {q['id']:26s} | {q['kind']:4s} | {q['map_id']:16s} | EXP={q['exp_reward']:5d} | GOLD={q['gold_reward']:4d} | ITEM={q['reward_item_id'] or '-':16s} | {q['title']}")
                    for q in rs
                ])
            elif sc == "quest-set":
                res = core.set_quest_reward(
                    args.quest_id, exp_reward=args.exp_reward, gold_reward=args.gold_reward, reward_item_id=args.reward_item_id
                )
                _emit(res, as_json)
            elif sc == "quest-scale":
                res = core.batch_scale_quest_rewards(
                    exp_mult=args.exp_mult, gold_mult=args.gold_mult, map_id=args.map_id, kind=args.kind, round_to=args.round_to
                )
                _emit(res, as_json)
            elif sc == "exp-curve":
                km = json.loads(args.kills_json) if args.kills_json else None
                res = core.simulate_exp_progression(kills_per_map=km, default_kills=args.default_kills, include_boss_exp=not args.no_boss)
                _emit(res, as_json, lambda d: (
                    print(f"EXP Curve Simulator ({d['formula']}, default n_i={d['default_kills']} kills/map)"),
                    [
                        print(
                            f"  #{s['stage_index']:2d} {s['map_id']:16s} | ExpLv={s['expected_level']:2d} | n={s['kills_n']:2d} "
                            f"| MainQ={s['main_quest_exp']:4d} SubQ={s['sub_quest_exp']:4d} Mon={s['monster_exp']:5d} "
                            f"| Cum(All)={s['cum_exp_all']:6d} -> Lv.{s['sim_level_all']:2d} (MainOnly Lv.{s['sim_level_main_only']:2d}) [{s['pacing_status']}]"
                        )
                        for s in d["stages"]
                    ],
                ))
            elif sc == "auto-sync":
                res = core.auto_balance_all_regions()
                _emit(res, as_json)
            return 0

        # ---------- AUDIO / BGM RESOURCE MANAGER ----------
        if args.command == "audio":
            sc = args.subcmd
            if sc == "list":
                rows = core.list_audio_resources(category=args.category, target_type=args.target_type)
                _emit(rows, as_json, lambda rs: (
                    print("(등록된 오디오 리소스 없음)") if not rs else [
                        print(
                            f"{r['id']:24s} | {r['category']:7s} | {'OK' if r['exists'] else 'MISS':4s} | "
                            f"{r['filename']:28s} | {r['korean_name']} | [{r['target_summary']}]"
                        )
                        for r in rs
                    ]
                ))
            elif sc == "show":
                res = core.get_audio_resource(args.audio_id)
                _emit(res, as_json)
            elif sc == "targets":
                rows = core.list_audio_target_candidates(args.target_type)
                _emit(rows, as_json, lambda rs: (
                    print("(자유 입력 가능 또는 목록 없음)") if not rs else [
                        print(f"  {r['id']:22s} | {r['label']}") for r in rs
                    ]
                ))
            elif sc == "upload":
                res = core.upload_audio_resource(
                    args.source_file,
                    category=args.category,
                    korean_name=args.korean_name,
                    english_filename=args.english_filename,
                    audio_id=args.audio_id,
                    target_type=args.target_type,
                    target_ids=args.target_ids,
                    description=args.description,
                    volume=args.volume,
                    loop=args.loop,
                    overwrite=args.overwrite,
                )
                _emit(res, as_json)
            elif sc == "register":
                res = core.register_audio_resource(
                    args.rel_path,
                    category=args.category,
                    korean_name=args.korean_name,
                    english_filename=args.english_filename,
                    audio_id=args.audio_id,
                    target_type=args.target_type,
                    target_ids=args.target_ids,
                    description=args.description,
                    volume=args.volume,
                    loop=args.loop,
                    overwrite=args.overwrite,
                )
                _emit(res, as_json)
            elif sc == "update":
                res = core.update_audio_resource(
                    args.audio_id,
                    category=args.category,
                    korean_name=args.korean_name,
                    english_filename=args.english_filename,
                    rename_file=not args.no_rename_file,
                    target_type=args.target_type,
                    target_ids=args.target_ids,
                    description=args.description,
                    volume=args.volume,
                    loop=args.loop,
                )
                _emit(res, as_json)
            elif sc == "delete":
                res = core.delete_audio_resource(args.audio_id, delete_file=args.delete_file)
                _emit(res, as_json)
            elif sc == "scan":
                rows = core.scan_unregistered_audio()
                _emit(rows, as_json, lambda rs: (
                    print("미등록 오디오 파일 없음.") if not rs else [
                        print(f"  {r['path']} ({r['file_size_mb']} MB, ascii_safe={r['ascii_safe']})") for r in rs
                    ]
                ))
            elif sc == "verify":
                res = core.verify_audio_resources()
                _emit(res, as_json, lambda d: (
                    print(f"Audio Verify: {'PASS' if d['ok'] else 'FAIL'} (tracks={d['total_tracks']}, rules={d.get('total_rules', 0)}, missing={d['missing_count']}, unregistered={len(d['unregistered'])})"),
                    [print(f"  [ISSUE] {i}") for i in d["issues"]],
                    [print(f"  [UNREGISTERED] {u['path']}") for u in d["unregistered"]],
                ))
                return 0 if res["ok"] else 1
            elif sc == "rule-list":
                rows = core.list_audio_routing_rules()
                _emit(rows, as_json, lambda rs: (
                    print("(등록된 상태 BGM 분기 규칙 없음)") if not rs else [
                        print(
                            f"[P{r['priority']:3d}] {r['id']:24s} | {'ON ' if r.get('enabled', True) else 'OFF'} | "
                            f"{r['condition']:16s} | {r['transition_sec']:.2f}s | -> {r['track_id'] or '(무음)'} ({r['track_korean_name']})"
                        )
                        for r in rs
                    ]
                ))
            elif sc == "rule-set":
                res = core.upsert_audio_routing_rule(
                    args.rule_id,
                    track_id=args.track_id,
                    label=args.label,
                    condition=args.condition,
                    priority=args.priority,
                    screen=args.screen,
                    map_ids=args.map_ids,
                    world_flag=args.world_flag,
                    target_monster_id=args.target_monster_id,
                    transition_sec=args.transition_sec,
                    enabled=args.enabled,
                    description=args.description,
                )
                _emit(res, as_json)
            elif sc == "rule-delete":
                res = core.delete_audio_routing_rule(args.rule_id)
                _emit(res, as_json)
            elif sc == "export-contract":
                res = core.export_audio_contract(out_dir=args.out_dir)
                _emit(res, as_json, lambda d: print(
                    f"[AudioContract] Exported v{d['contract_version']} -> {d['context_path']} "
                    f"(maps={d['map_count']}, missing_map_bgm={d['missing_map_bgm_count']}, "
                    f"bosses={d['boss_count']}, missing_boss_bgm={d['missing_boss_bgm_count']}, "
                    f"tracks={d['existing_track_count']})"
                ))
            elif sc == "bridge-show":
                res = core.get_audio_bridge_config()
                _emit(res, as_json)
            elif sc == "bridge-set":
                res = core.set_audio_bridge_config(
                    peer_inbox_dir=args.peer_inbox_dir,
                    local_inbox_dir=args.local_inbox_dir,
                    default_model_id=args.default_model_id,
                )
                _emit(res, as_json)
            elif sc == "req-list":
                rows = core.list_audio_requests(status=args.status)
                _emit(rows, as_json, lambda rs: (
                    print("(등록된 오디오 제작 요청 없음)") if not rs else [
                        print(f"{r['request_id']} | {r['status']:9s} | {r['category']:8s} | {r['id']:24s} | {r['name']}")
                        for r in rs
                    ]
                ))
            elif sc == "req-add":
                res = core.add_audio_request(
                    job_id=args.job_id,
                    name=args.name,
                    category=args.category,
                    prompt=args.prompt,
                    duration_sec=args.duration_sec,
                    bpm=args.bpm,
                    volume=args.volume,
                    loop=args.loop,
                    crossfade_sec=args.crossfade_sec,
                    variant_of=args.variant_of,
                    pitch_min=args.pitch_min,
                    pitch_max=args.pitch_max,
                    cooldown_sec=args.cooldown_sec,
                    max_voices=args.max_voices,
                    target_lufs=args.target_lufs,
                    seed=args.seed,
                    steps=args.steps,
                    cfg_scale=args.cfg_scale,
                    target_type=args.target_type,
                    target_ids=args.target_ids,
                    notes=args.notes,
                    overwrite=args.overwrite,
                )
                _emit(res, as_json)
            elif sc == "req-delete":
                res = core.delete_audio_request(args.req_id)
                _emit(res, as_json)
            elif sc == "req-export-gaf":
                res = core.export_gaf_batch(
                    out_path=args.out_path,
                    model_id=args.model_id,
                    status=args.status,
                    request_ids=args.request_ids,
                    mark_sent=args.mark_sent,
                )
                _emit(res, as_json, lambda d: print(
                    f"[GAF-Export] Exported {d['job_count']} job(s) ({d['schema_version']}) -> {d['out_path']} (marked_sent={d['marked_sent']})"
                ))
            elif sc == "import-bundle":
                res = core.import_audio_bundle(
                    args.bundle_dir,
                    manifest_file=args.manifest_file,
                    overwrite=args.overwrite,
                    dry_run=args.dry_run,
                    refresh_contract=not args.no_refresh_contract,
                )
                def _fmt_import(d):
                    if d.get("dry_run"):
                        print(f"[AudioBundle] DRY-RUN PASS ({d['detected_format']}): {d['tracks_count']} tracks, {d['rules_count']} rules ready from {d['bundle_dir']}")
                        for pt in d.get("tracks_planned", []):
                            print(f"  + [{pt['action']}] {pt['id']} -> {pt['target_path']} ({pt['korean_name']})")
                    else:
                        print(
                            f"[AudioBundle] IMPORT {'PASS' if d['ok'] else 'WARN'} ({d['detected_format']}): "
                            f"tracks={d['imported_tracks_count']}, rules={d['imported_rules_count']}, "
                            f"completed_requests={len(d.get('completed_request_ids', []))}, "
                            f"contract_refreshed={d['contract_refreshed']}"
                        )
                _emit(res, as_json, _fmt_import)
                return 0 if res.get("ok", True) else 1
            elif sc == "inbox-list":
                rows = core.list_audio_inbox()
                _emit(rows, as_json, lambda rs: (
                    print("audio_inbox/ 에 대기 중인 납품 번들이 없습니다.") if not rs else [
                        print(f"  {r['batch']:18s} | {r['format']:20s} | {r['manifest']}") for r in rs
                    ]
                ))
            elif sc == "inbox-import":
                res = core.import_audio_inbox(
                    batch=args.batch,
                    overwrite=args.overwrite,
                    dry_run=args.dry_run,
                    archive=not args.no_archive,
                )
                _emit(res, as_json)
                return 0 if res.get("ok", True) else 1
            return 0

    except Exception as e:
        if as_json:
            print(json.dumps({"error": str(e)}, ensure_ascii=False), file=sys.stderr)
        else:
            print(f"[ERROR] {e}", file=sys.stderr)
        return 1

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
