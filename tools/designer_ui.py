"""
Desktop GUI for Chronicle of Mount Jangbaek - Game Designer Tool.
Uses Python standard tkinter + Pillow (PIL.ImageTk) and calls tools/designer_core.py.

Tabs:
1. 맵 제작 및 수정 (Map Editor) - Interactive PNG tilemap painter, flood-fill, resize, new map
2. 아트 리소스 업로드 (Art Upload) - Gallery preview, file upload, art_mapping.txt & docs sync
3. 아트 요구사항 기록 (Art Requests) - Pending art prompt queue for future LLM image generation
4. 기획 문서 편집기 (Design Doc Editor) - JSON parser -> structured form UI + single/global search
"""
from __future__ import annotations

import copy
import json
import math
import os
import threading
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple
import tkinter as tk
from tkinter import colorchooser, filedialog, messagebox, simpledialog, ttk

from PIL import Image, ImageDraw, ImageTk

from designer_core import (
    ART_CATEGORIES,
    ART_GEN_PROVIDERS,
    AUDIO_CATEGORIES,
    AUDIO_ROUTING_CONDITIONS,
    AUDIO_ROUTING_SCREENS,
    AUDIO_TARGET_TYPES,
    DESIGN_DOCS,
    MAP_CURVE_FUNCTIONS,
    SKILL_COST_TYPES,
    SKILL_EFFECT_CATALOG,
    SKILL_TARGETS,
    DesignerCore,
)


BG_DARK = "#181a24"
BG_PANEL = "#212432"
BG_INPUT = "#2a2e40"
FG_TEXT = "#eef0f7"
FG_MUTED = "#a6adc8"
ACCENT = "#d4a24c"
ACCENT_BLUE = "#5b9bd5"


class DesignerApp(tk.Tk):
    def __init__(self, core: Optional[DesignerCore] = None):
        super().__init__()
        self.core = core or DesignerCore()
        self.title("잿빛 왕관의 연대기 — 기획자용 통합 툴 (UI + CLI)")
        self.geometry("1360x840")
        self.minsize(1120, 700)
        self.configure(bg=BG_DARK)

        self._setup_styles()
        self._photo_cache: Dict[Tuple[str, int, int], ImageTk.PhotoImage] = {}

        # Status bar at bottom
        self.status_var = tk.StringVar(value=f"준비 완료 | 워크스페이스: {self.core.root}")
        status_bar = tk.Label(
            self, textvariable=self.status_var, anchor="w",
            bg="#12141c", fg=ACCENT, padx=12, pady=5, font=("Malgun Gothic", 9)
        )
        status_bar.pack(side="bottom", fill="x")

        # Main notebook (4 tabs)
        self.notebook = ttk.Notebook(self)
        self.notebook.pack(fill="both", expand=True, padx=8, pady=(8, 2))

        self.tab_map = MapEditorTab(self.notebook, self)
        self.tab_art = ArtUploadTab(self.notebook, self)
        self.tab_req = ArtRequestTab(self.notebook, self)
        self.tab_doc = DesignDocTab(self.notebook, self)
        self.tab_lobby = LobbyEditorTab(self.notebook, self)
        self.tab_hud = HudEditorTab(self.notebook, self)
        self.tab_skill = SkillPipelineTab(self.notebook, self)
        self.tab_socket = WeaponSocketTab(self.notebook, self)
        self.tab_stage = ArtStageReviewTab(self.notebook, self)
        self.tab_balance = MonsterBalanceTab(self.notebook, self)
        self.tab_audio = AudioResourceTab(self.notebook, self)

        self.notebook.add(self.tab_map, text="  1. 맵 제작/수정  ")
        self.notebook.add(self.tab_art, text="  2. 아트 업로드  ")
        self.notebook.add(self.tab_req, text="  3. 아트 요구사항  ")
        self.notebook.add(self.tab_doc, text="  4. 기획 문서(JSON)  ")
        self.notebook.add(self.tab_lobby, text="  5. 로비 화면 편집  ")
        self.notebook.add(self.tab_hud, text="  6. 인플레이 UI 편집  ")
        self.notebook.add(self.tab_skill, text="  7. 스킬 파이프라인  ")
        self.notebook.add(self.tab_socket, text="  8. 무기 손 소켓  ")
        self.notebook.add(self.tab_stage, text="  9. 아트 시안 검토  ")
        self.notebook.add(self.tab_balance, text=" 10. 몬스터·지역 밸런스 ")
        self.notebook.add(self.tab_audio, text=" 11. 오디오·BGM 리소스 ")

        self.notebook.bind("<<NotebookTabChanged>>", self._on_tab_changed)

    def _setup_styles(self) -> None:
        style = ttk.Style(self)
        try:
            style.theme_use("clam")
        except Exception:
            pass
        style.configure(".", background=BG_PANEL, foreground=FG_TEXT, font=("Malgun Gothic", 10))
        style.configure("TFrame", background=BG_PANEL)
        style.configure("TLabel", background=BG_PANEL, foreground=FG_TEXT)
        style.configure("Header.TLabel", background=BG_PANEL, foreground=ACCENT, font=("Malgun Gothic", 11, "bold"))
        style.configure("Muted.TLabel", background=BG_PANEL, foreground=FG_MUTED, font=("Malgun Gothic", 9))
        style.configure("TButton", background="#343a52", foreground=FG_TEXT, padding=(10, 5))
        style.map("TButton", background=[("active", "#454d6e")])
        style.configure("Accent.TButton", background="#8c3b32", foreground="#ffffff", padding=(10, 5))
        style.map("Accent.TButton", background=[("active", "#b34d42")])
        style.configure("TEntry", fieldbackground=BG_INPUT, foreground=FG_TEXT, insertcolor=FG_TEXT)
        style.configure("TCombobox", fieldbackground=BG_INPUT, foreground=FG_TEXT, background="#343a52")
        style.configure("TNotebook", background=BG_DARK, borderwidth=0)
        style.configure("TNotebook.Tab", background="#242838", foreground=FG_MUTED, padding=(14, 7))
        style.map("TNotebook.Tab", background=[("selected", "#353c56")], foreground=[("selected", ACCENT)])
        style.configure("Treeview", background=BG_INPUT, fieldbackground=BG_INPUT, foreground=FG_TEXT, rowheight=26)
        style.configure("Treeview.Heading", background="#2d3247", foreground=ACCENT, font=("Malgun Gothic", 9, "bold"))
        style.map("Treeview", background=[("selected", "#3f537a")])

    def set_status(self, msg: str) -> None:
        self.status_var.set(msg)

    def get_photo(
        self,
        rel_or_abs_path: str | Path,
        w: int,
        h: int,
        force_reload: bool = False,
        crop_size: Optional[Tuple[int, int]] = None,
    ) -> Optional[ImageTk.PhotoImage]:
        p = Path(rel_or_abs_path)
        if not p.is_absolute():
            p = self.core.root / p
        key = (str(p), w, h, crop_size)
        if not force_reload and key in self._photo_cache:
            return self._photo_cache[key]
        if not p.exists():
            return None
        try:
            with Image.open(p) as im:
                im = im.convert("RGBA")
                if crop_size and crop_size[0] > 0 and crop_size[1] > 0:
                    im = im.crop((0, 0, min(im.width, crop_size[0]), min(im.height, crop_size[1])))
                im = im.resize((w, h), Image.Resampling.NEAREST)
                photo = ImageTk.PhotoImage(im)
                self._photo_cache[key] = photo
                return photo
        except Exception:
            return None

    def _on_tab_changed(self, _event=None) -> None:
        idx = self.notebook.index(self.notebook.select())
        if idx == 0:
            self.tab_map.refresh_map_list()
        elif idx == 1:
            self.tab_art.refresh_all()
        elif idx == 2:
            self.tab_req.refresh_requests()
        elif idx == 3:
            self.tab_doc.refresh_records()
        elif idx == 4:
            self.tab_lobby.reload_layout()
        elif idx == 5:
            self.tab_hud.reload_layout()
        elif idx == 6:
            self.tab_skill.reload_all()
        elif idx == 7:
            self.tab_socket.reload_all()
        elif idx == 8:
            self.tab_stage.reload_all()
        elif idx == 9:
            self.tab_balance.reload_all()
        elif idx == 10:
            self.tab_audio.reload_all()


# ======================================================================
# TAB 1: MAP EDITOR (맵 제작 및 수정)
# ======================================================================
class MapEditorTab(ttk.Frame):
    SYMMETRY_LABELS = [
        ("none", "없음"),
        ("x", "좌우(X)"),
        ("y", "상하(Y)"),
        ("xy", "4방(XY)"),
    ]
    FILL_SIDE_LABELS = [
        ("none", "선만 그리기"),
        ("above", "위/왼쪽 채움"),
        ("below", "아래/오른쪽 채움"),
    ]

    def __init__(self, parent, app: DesignerApp):
        super().__init__(parent)
        self.app = app
        self.core = app.core

        self.current_map_id: Optional[str] = None
        self.current_comments: List[str] = []
        self.grid_data: List[List[int]] = []
        self.undo_stack: List[List[List[int]]] = []
        self.redo_stack: List[List[List[int]]] = []
        self.selected_tile_id: int = 0

        # Interactive tool state
        self.tool_mode = tk.StringVar(value="brush")  # brush | line | rect | ellipse | fill | stamp_copy | stamp_paste
        self.brush_size = tk.IntVar(value=1)
        self.shape_outline = tk.BooleanVar(value=False)
        self.symmetry_label_var = tk.StringVar(value="없음")
        self.cell_px = tk.IntVar(value=28)
        self.show_grid_lines = tk.BooleanVar(value=True)
        self.show_precision_panel = tk.BooleanVar(value=True)
        self.dirty = False

        # Drag / pick / preview / stamp state
        self._drag_start: Optional[Tuple[int, int]] = None
        self._drag_current: Optional[Tuple[int, int]] = None
        self._brush_dragging: bool = False
        self._preview_points: List[Tuple[int, int]] = []
        self._pick_target: Optional[str] = None  # None | rect_origin | line_start | line_end | curve_origin | scatter_start | scatter_end
        self._stamp_buffer: Optional[List[List[int]]] = None

        # Precision panel variables
        self.rect_anchor_var = tk.StringVar(value="top_left")
        self.rect_x_var = tk.StringVar(value="2")
        self.rect_y_var = tk.StringVar(value="2")
        self.rect_w_var = tk.StringVar(value="8")
        self.rect_h_var = tk.StringVar(value="5")
        self.rect_outline_var = tk.BooleanVar(value=False)
        self.rect_thick_var = tk.StringVar(value="1")
        self.rect_sym_var = tk.BooleanVar(value=True)

        self.line_x0_var = tk.StringVar(value="2")
        self.line_y0_var = tk.StringVar(value="2")
        self.line_x1_var = tk.StringVar(value="18")
        self.line_y1_var = tk.StringVar(value="10")
        self.line_thick_var = tk.StringVar(value="1")
        self.line_sym_var = tk.BooleanVar(value=True)

        self.curve_func_var = tk.StringVar(value="sine")
        self.curve_axis_var = tk.StringVar(value="x")
        self.curve_start_var = tk.StringVar(value="1")
        self.curve_end_var = tk.StringVar(value="22")
        self.curve_thick_var = tk.StringVar(value="1")
        self.curve_fill_side_var = tk.StringVar(value="선만 그리기")
        self.curve_sym_var = tk.BooleanVar(value=False)
        self.curve_filled_var = tk.BooleanVar(value=False)
        self.curve_param_vars: Dict[str, tk.StringVar] = {
            "a": tk.StringVar(value="0.08"),
            "b": tk.StringVar(value="9"),
            "x0": tk.StringVar(value="1"),
            "h": tk.StringVar(value="12"),
            "k": tk.StringVar(value="9"),
            "amp": tk.StringVar(value="4"),
            "period": tk.StringVar(value="16"),
            "phase": tk.StringVar(value="0"),
            "cx": tk.StringVar(value="12"),
            "cy": tk.StringVar(value="9"),
            "rx": tk.StringVar(value="6"),
            "ry": tk.StringVar(value="4"),
        }

        self.rep_from_var = tk.StringVar(value="0")
        self.rep_to_var = tk.StringVar(value="2")
        self.rep_use_rect_var = tk.BooleanVar(value=False)
        self.rep_x0_var = tk.StringVar(value="0")
        self.rep_y0_var = tk.StringVar(value="0")
        self.rep_x1_var = tk.StringVar(value="20")
        self.rep_y1_var = tk.StringVar(value="15")

        self.scat_x0_var = tk.StringVar(value="1")
        self.scat_y0_var = tk.StringVar(value="1")
        self.scat_x1_var = tk.StringVar(value="22")
        self.scat_y1_var = tk.StringVar(value="16")
        self.scat_density_var = tk.StringVar(value="15")
        self.scat_only_on_chk = tk.BooleanVar(value=True)
        self.scat_only_on_var = tk.StringVar(value="0")
        self.scat_seed_var = tk.StringVar(value="")

        self.tile_specs: List[Dict[str, Any]] = []
        self.art_lookup: Dict[int, str] = {}
        self.palette_buttons: Dict[int, tk.Button] = {}
        self._tile_item_ids: List[List[int]] = []

        self._build_ui()
        self.refresh_tile_palette()
        self.refresh_map_list()

    def _get_symmetry_code(self) -> str:
        lbl = self.symmetry_label_var.get()
        for code, text in self.SYMMETRY_LABELS:
            if text == lbl:
                return code
        return "none"

    def _get_fill_side_code(self) -> str:
        lbl = self.curve_fill_side_var.get()
        for code, text in self.FILL_SIDE_LABELS:
            if text == lbl:
                return code
        return "none"

    def _build_ui(self) -> None:
        # Top toolbar Row 1: Map management & view controls
        bar1 = ttk.Frame(self, padding=(8, 6, 8, 2))
        bar1.pack(fill="x")

        ttk.Label(bar1, text="맵 선택:").pack(side="left", padx=(0, 4))
        self.map_combo = ttk.Combobox(bar1, state="readonly", width=26)
        self.map_combo.pack(side="left", padx=(0, 6))
        self.map_combo.bind("<<ComboboxSelected>>", lambda _e: self.load_selected_map())

        ttk.Button(bar1, text="새 맵", command=self.open_new_map_dialog).pack(side="left", padx=2)
        ttk.Button(bar1, text="크기", command=self.open_resize_dialog).pack(side="left", padx=2)
        ttk.Button(bar1, text="되돌리기", command=self.undo).pack(side="left", padx=2)
        ttk.Button(bar1, text="다시실행", command=self.redo).pack(side="left", padx=2)
        ttk.Button(bar1, text="검증", command=self.validate_maps).pack(side="left", padx=2)
        ttk.Button(bar1, text="맵 저장", style="Accent.TButton", command=self.save_current_map).pack(side="left", padx=(6, 10))

        ttk.Checkbutton(bar1, text="격자", variable=self.show_grid_lines, command=self.redraw_canvas).pack(side="left", padx=4)
        ttk.Label(bar1, text="줌:").pack(side="left", padx=(6, 2))
        zoom_cb = ttk.Combobox(bar1, state="readonly", width=4, values=[16, 24, 28, 32, 40], textvariable=self.cell_px)
        zoom_cb.pack(side="left")
        zoom_cb.bind("<<ComboboxSelected>>", lambda _e: self.redraw_canvas())

        self.panel_toggle_btn = ttk.Button(bar1, text="정밀/함수 패널 숨김 ▶", command=self._toggle_precision_panel)
        self.panel_toggle_btn.pack(side="right", padx=(6, 0))

        self.coord_label = ttk.Label(bar1, text="좌표: -", style="Header.TLabel")
        self.coord_label.pack(side="right", padx=8)

        # Top toolbar Row 2: Interactive drawing tools & modifiers
        bar2 = ttk.Frame(self, padding=(8, 2, 8, 5))
        bar2.pack(fill="x")

        ttk.Label(bar2, text="도구:", style="Muted.TLabel").pack(side="left", padx=(0, 4))
        tools = [
            ("브러시", "brush"),
            ("직선(드래그)", "line"),
            ("직사각형(드래그)", "rect"),
            ("타원/원(드래그)", "ellipse"),
            ("채우기(Fill)", "fill"),
            ("스탬프 복사", "stamp_copy"),
            ("스탬프 찍기", "stamp_paste"),
        ]
        for label, val in tools:
            ttk.Radiobutton(
                bar2, text=label, variable=self.tool_mode, value=val, command=self._on_tool_mode_changed
            ).pack(side="left", padx=3)

        ttk.Separator(bar2, orient="vertical").pack(side="left", fill="y", padx=8, pady=2)

        ttk.Label(bar2, text="두께/크기:").pack(side="left", padx=(0, 2))
        ttk.Spinbox(bar2, from_=1, to=9, width=3, textvariable=self.brush_size).pack(side="left", padx=(0, 6))

        ttk.Checkbutton(bar2, text="테두리만", variable=self.shape_outline).pack(side="left", padx=4)

        ttk.Label(bar2, text="대칭:").pack(side="left", padx=(6, 2))
        sym_cb = ttk.Combobox(
            bar2,
            state="readonly",
            width=8,
            values=[lbl for _, lbl in self.SYMMETRY_LABELS],
            textvariable=self.symmetry_label_var,
        )
        sym_cb.pack(side="left")

        self.pick_banner_var = tk.StringVar(value="")
        self.pick_banner = ttk.Label(bar2, textvariable=self.pick_banner_var, foreground="#6fe3c1")
        self.pick_banner.pack(side="right", padx=6)

        # Body split: Left tile palette | Center scrollable canvas | Right precision placement panel
        self.body_pane = ttk.PanedWindow(self, orient="horizontal")
        self.body_pane.pack(fill="both", expand=True, padx=8, pady=(0, 6))

        # Left Palette
        pal_outer = ttk.Frame(self.body_pane, width=255)
        self.body_pane.add(pal_outer, weight=0)
        ttk.Label(pal_outer, text="타일 팔레트 (우클릭: 스포이드)", style="Header.TLabel").pack(anchor="w", padx=6, pady=(4, 4))

        pal_canvas = tk.Canvas(pal_outer, bg=BG_INPUT, highlightthickness=0, width=240)
        pal_scroll = ttk.Scrollbar(pal_outer, orient="vertical", command=pal_canvas.yview)
        self.pal_inner = ttk.Frame(pal_canvas)
        self.pal_inner.bind("<Configure>", lambda _e: pal_canvas.configure(scrollregion=pal_canvas.bbox("all")))
        pal_canvas.create_window((0, 0), window=self.pal_inner, anchor="nw")
        pal_canvas.configure(yscrollcommand=pal_scroll.set)
        pal_canvas.pack(side="left", fill="both", expand=True)
        pal_scroll.pack(side="right", fill="y")

        # Center Map Canvas
        canvas_frame = ttk.Frame(self.body_pane)
        self.body_pane.add(canvas_frame, weight=1)

        self.canvas = tk.Canvas(canvas_frame, bg="#11131a", highlightthickness=0)
        h_scroll = ttk.Scrollbar(canvas_frame, orient="horizontal", command=self.canvas.xview)
        v_scroll = ttk.Scrollbar(canvas_frame, orient="vertical", command=self.canvas.yview)
        self.canvas.configure(xscrollcommand=h_scroll.set, yscrollcommand=v_scroll.set)
        self.canvas.grid(row=0, column=0, sticky="nsew")
        v_scroll.grid(row=0, column=1, sticky="ns")
        h_scroll.grid(row=1, column=0, sticky="ew")
        canvas_frame.rowconfigure(0, weight=1)
        canvas_frame.columnconfigure(0, weight=1)

        self.canvas.bind("<Button-1>", self._on_canvas_click)
        self.canvas.bind("<B1-Motion>", self._on_canvas_drag)
        self.canvas.bind("<ButtonRelease-1>", self._on_canvas_release)
        self.canvas.bind("<Button-3>", self._on_canvas_eyedrop)
        self.canvas.bind("<Motion>", self._on_canvas_hover)
        self.canvas.bind("<Leave>", self._on_canvas_leave)

        # Keyboard shortcuts (only active when Tab 1 is selected & focus is not in text input)
        self.app.bind_all("<Control-z>", self._on_shortcut_undo, add="+")
        self.app.bind_all("<Control-Z>", self._on_shortcut_undo, add="+")
        self.app.bind_all("<Control-y>", self._on_shortcut_redo, add="+")
        self.app.bind_all("<Control-Y>", self._on_shortcut_redo, add="+")
        self.app.bind_all("<Escape>", self._on_shortcut_escape, add="+")

        # Right Precision & Function Placement Panel
        self.right_panel = ttk.Frame(self.body_pane, width=320)
        self.body_pane.add(self.right_panel, weight=0)
        self._build_precision_panel(self.right_panel)

    def _toggle_precision_panel(self) -> None:
        if self.show_precision_panel.get():
            self.body_pane.forget(self.right_panel)
            self.show_precision_panel.set(False)
            self.panel_toggle_btn.configure(text="◀ 정밀/함수 패널 열기")
        else:
            self.body_pane.add(self.right_panel, weight=0)
            self.show_precision_panel.set(True)
            self.panel_toggle_btn.configure(text="정밀/함수 패널 숨김 ▶")

    def _build_precision_panel(self, parent: ttk.Frame) -> None:
        ttk.Label(parent, text="정밀 도형 · 함수 곡선 배치", style="Header.TLabel").pack(anchor="w", padx=8, pady=(4, 2))
        ttk.Label(
            parent,
            text="선택된 타일로 정확한 좌표/함수 모양을 미리보고 배치합니다.",
            style="Muted.TLabel",
            wraplength=300,
        ).pack(anchor="w", padx=8, pady=(0, 6))

        nb = ttk.Notebook(parent)
        nb.pack(fill="both", expand=True, padx=4, pady=(0, 4))
        self.prec_nb = nb

        # --- Sub-tab 1: Rectangle ---
        t_rect = ttk.Frame(nb, padding=8)
        nb.add(t_rect, text="직사각형")

        ttk.Label(t_rect, text="기준점 모드:", style="Header.TLabel").pack(anchor="w")
        anc_f = ttk.Frame(t_rect)
        anc_f.pack(fill="x", pady=(2, 6))
        ttk.Radiobutton(anc_f, text="왼쪽 위 꼭짓점 (x, y)", variable=self.rect_anchor_var, value="top_left").pack(anchor="w")
        ttk.Radiobutton(anc_f, text="중심점 (cx, cy)", variable=self.rect_anchor_var, value="center").pack(anchor="w")

        grid_r = ttk.Frame(t_rect)
        grid_r.pack(fill="x", pady=2)
        for row_idx, (l1, v1, l2, v2) in enumerate([
            ("기준 X:", self.rect_x_var, "기준 Y:", self.rect_y_var),
            ("가로 W:", self.rect_w_var, "세로 H:", self.rect_h_var),
        ]):
            ttk.Label(grid_r, text=l1).grid(row=row_idx, column=0, sticky="w", padx=(0, 4), pady=3)
            ttk.Entry(grid_r, textvariable=v1, width=7).grid(row=row_idx, column=1, padx=(0, 10), pady=3)
            ttk.Label(grid_r, text=l2).grid(row=row_idx, column=2, sticky="w", padx=(0, 4), pady=3)
            ttk.Entry(grid_r, textvariable=v2, width=7).grid(row=row_idx, column=3, pady=3)

        ttk.Button(
            t_rect, text="📍 맵 클릭으로 기준점 (X, Y) 찍기", command=lambda: self._start_pick_mode("rect_origin")
        ).pack(fill="x", pady=(4, 6))

        opt_r = ttk.Frame(t_rect)
        opt_r.pack(fill="x", pady=2)
        ttk.Checkbutton(opt_r, text="테두리만 (Outline)", variable=self.rect_outline_var).pack(side="left")
        ttk.Label(opt_r, text="두께:").pack(side="left", padx=(10, 2))
        ttk.Entry(opt_r, textvariable=self.rect_thick_var, width=4).pack(side="left")

        ttk.Checkbutton(t_rect, text="상단 대칭 모드 함께 적용", variable=self.rect_sym_var).pack(anchor="w", pady=(4, 8))

        btn_r = ttk.Frame(t_rect)
        btn_r.pack(fill="x")
        ttk.Button(btn_r, text="미리보기", command=self._preview_rect_panel).pack(side="left", expand=True, fill="x", padx=(0, 3))
        ttk.Button(btn_r, text="배치 적용", style="Accent.TButton", command=self._apply_rect_panel).pack(side="left", expand=True, fill="x", padx=(3, 0))
        ttk.Button(t_rect, text="미리보기 해제", command=self.clear_preview).pack(fill="x", pady=(6, 0))

        # --- Sub-tab 2: Line ---
        t_line = ttk.Frame(nb, padding=8)
        nb.add(t_line, text="직선")

        grid_l = ttk.Frame(t_line)
        grid_l.pack(fill="x", pady=2)
        for row_idx, (l1, v1, l2, v2) in enumerate([
            ("시작 X0:", self.line_x0_var, "시작 Y0:", self.line_y0_var),
            ("끝 X1:", self.line_x1_var, "끝 Y1:", self.line_y1_var),
        ]):
            ttk.Label(grid_l, text=l1).grid(row=row_idx, column=0, sticky="w", padx=(0, 4), pady=3)
            ttk.Entry(grid_l, textvariable=v1, width=7).grid(row=row_idx, column=1, padx=(0, 10), pady=3)
            ttk.Label(grid_l, text=l2).grid(row=row_idx, column=2, sticky="w", padx=(0, 4), pady=3)
            ttk.Entry(grid_l, textvariable=v2, width=7).grid(row=row_idx, column=3, pady=3)

        pick_l = ttk.Frame(t_line)
        pick_l.pack(fill="x", pady=(4, 6))
        ttk.Button(pick_l, text="📍 시작점 찍기", command=lambda: self._start_pick_mode("line_start")).pack(side="left", expand=True, fill="x", padx=(0, 2))
        ttk.Button(pick_l, text="📍 끝점 찍기", command=lambda: self._start_pick_mode("line_end")).pack(side="left", expand=True, fill="x", padx=(2, 0))

        opt_l = ttk.Frame(t_line)
        opt_l.pack(fill="x", pady=2)
        ttk.Label(opt_l, text="선 두께 (타일):").pack(side="left", padx=(0, 4))
        ttk.Entry(opt_l, textvariable=self.line_thick_var, width=5).pack(side="left")

        ttk.Checkbutton(t_line, text="상단 대칭 모드 함께 적용", variable=self.line_sym_var).pack(anchor="w", pady=(6, 8))

        btn_l = ttk.Frame(t_line)
        btn_l.pack(fill="x")
        ttk.Button(btn_l, text="미리보기", command=self._preview_line_panel).pack(side="left", expand=True, fill="x", padx=(0, 3))
        ttk.Button(btn_l, text="배치 적용", style="Accent.TButton", command=self._apply_line_panel).pack(side="left", expand=True, fill="x", padx=(3, 0))
        ttk.Button(t_line, text="미리보기 해제", command=self.clear_preview).pack(fill="x", pady=(6, 0))

        # --- Sub-tab 3: Math Curve ---
        t_curve = ttk.Frame(nb, padding=8)
        nb.add(t_curve, text="함수 곡선")

        fn_row = ttk.Frame(t_curve)
        fn_row.pack(fill="x", pady=(0, 4))
        ttk.Label(fn_row, text="함수:").pack(side="left", padx=(0, 4))
        self._curve_label_to_key = {meta["label"]: key for key, meta in MAP_CURVE_FUNCTIONS.items()}
        self._curve_key_to_label = {key: meta["label"] for key, meta in MAP_CURVE_FUNCTIONS.items()}
        self.curve_func_label_var = tk.StringVar(value=self._curve_key_to_label["sine"])
        curve_cb = ttk.Combobox(
            fn_row,
            state="readonly",
            values=list(self._curve_label_to_key.keys()),
            textvariable=self.curve_func_label_var,
        )
        curve_cb.pack(side="left", fill="x", expand=True)
        curve_cb.bind("<<ComboboxSelected>>", lambda _e: self._rebuild_curve_param_fields())

        self.curve_formula_var = tk.StringVar(value="")
        tk.Label(
            t_curve,
            textvariable=self.curve_formula_var,
            bg="#151824",
            fg="#f2ca70",
            font=("Consolas", 9, "bold"),
            padx=6,
            pady=4,
            anchor="w",
        ).pack(fill="x", pady=(0, 6))

        axis_row = ttk.Frame(t_curve)
        axis_row.pack(fill="x", pady=(0, 4))
        ttk.Label(axis_row, text="축:").pack(side="left", padx=(0, 4))
        ttk.Radiobutton(axis_row, text="가로 y=f(x)", variable=self.curve_axis_var, value="x", command=self._rebuild_curve_param_fields).pack(side="left", padx=2)
        ttk.Radiobutton(axis_row, text="세로 x=f(y)", variable=self.curve_axis_var, value="y", command=self._rebuild_curve_param_fields).pack(side="left", padx=2)

        dom_row = ttk.Frame(t_curve)
        dom_row.pack(fill="x", pady=2)
        ttk.Label(dom_row, text="범위 시작:").pack(side="left")
        ttk.Entry(dom_row, textvariable=self.curve_start_var, width=5).pack(side="left", padx=(2, 6))
        ttk.Label(dom_row, text="끝:").pack(side="left")
        ttk.Entry(dom_row, textvariable=self.curve_end_var, width=5).pack(side="left", padx=(2, 6))
        ttk.Label(dom_row, text="두께:").pack(side="left")
        ttk.Entry(dom_row, textvariable=self.curve_thick_var, width=4).pack(side="left", padx=(2, 0))

        # Dynamic parameters frame per function type
        self.curve_params_frame = ttk.Frame(t_curve)
        self.curve_params_frame.pack(fill="x", pady=(4, 4))

        fill_row = ttk.Frame(t_curve)
        fill_row.pack(fill="x", pady=2)
        ttk.Label(fill_row, text="채움:").pack(side="left", padx=(0, 4))
        ttk.Combobox(
            fill_row,
            state="readonly",
            width=15,
            values=[lbl for _, lbl in self.FILL_SIDE_LABELS],
            textvariable=self.curve_fill_side_var,
        ).pack(side="left", fill="x", expand=True)

        ttk.Checkbutton(t_curve, text="상단 대칭 모드 함께 적용", variable=self.curve_sym_var).pack(anchor="w", pady=(2, 4))

        ttk.Button(
            t_curve, text="📍 맵 클릭으로 기준점(꼭짓점/중심) 지정", command=lambda: self._start_pick_mode("curve_origin")
        ).pack(fill="x", pady=(0, 6))

        # Presets for quick curve shaping
        pre_f = ttk.LabelFrame(t_curve, text="빠른 프리셋", padding=4)
        pre_f.pack(fill="x", pady=(0, 6))
        p_row1 = ttk.Frame(pre_f)
        p_row1.pack(fill="x", pady=1)
        ttk.Button(p_row1, text="대각선 도로", command=lambda: self._apply_curve_preset("diag")).pack(side="left", expand=True, fill="x", padx=1)
        ttk.Button(p_row1, text="포물선 아치", command=lambda: self._apply_curve_preset("arch")).pack(side="left", expand=True, fill="x", padx=1)
        p_row2 = ttk.Frame(pre_f)
        p_row2.pack(fill="x", pady=1)
        ttk.Button(p_row2, text="S자 강/길", command=lambda: self._apply_curve_preset("river")).pack(side="left", expand=True, fill="x", padx=1)
        ttk.Button(p_row2, text="원형 광장", command=lambda: self._apply_curve_preset("plaza")).pack(side="left", expand=True, fill="x", padx=1)

        btn_c = ttk.Frame(t_curve)
        btn_c.pack(fill="x")
        ttk.Button(btn_c, text="미리보기", command=self._preview_curve_panel).pack(side="left", expand=True, fill="x", padx=(0, 3))
        ttk.Button(btn_c, text="배치 적용", style="Accent.TButton", command=self._apply_curve_panel).pack(side="left", expand=True, fill="x", padx=(3, 0))
        ttk.Button(t_curve, text="미리보기 해제", command=self.clear_preview).pack(fill="x", pady=(5, 0))

        self._rebuild_curve_param_fields()

        # --- Sub-tab 4: Batch Replace, Scatter & Stamp Utilities ---
        t_util = ttk.Frame(nb, padding=8)
        nb.add(t_util, text="일괄·유틸")

        # 4-A. Replace
        rep_lf = ttk.LabelFrame(t_util, text="특정 타일 일괄 치환", padding=6)
        rep_lf.pack(fill="x", pady=(0, 6))
        r1 = ttk.Frame(rep_lf)
        r1.pack(fill="x", pady=2)
        ttk.Label(r1, text="기존 ID:").pack(side="left")
        ttk.Entry(r1, textvariable=self.rep_from_var, width=5).pack(side="left", padx=(2, 4))
        ttk.Button(r1, text="선택값", width=6, command=lambda: self.rep_from_var.set(str(self.selected_tile_id))).pack(side="left", padx=(0, 6))
        ttk.Label(r1, text="→ 새 ID:").pack(side="left")
        ttk.Entry(r1, textvariable=self.rep_to_var, width=5).pack(side="left", padx=(2, 4))
        ttk.Button(r1, text="선택값", width=6, command=lambda: self.rep_to_var.set(str(self.selected_tile_id))).pack(side="left")

        ttk.Checkbutton(rep_lf, text="지정 영역만 치환 (x0,y0 ~ x1,y1)", variable=self.rep_use_rect_var).pack(anchor="w", pady=(3, 2))
        r2 = ttk.Frame(rep_lf)
        r2.pack(fill="x", pady=1)
        for lbl, var in [("x0", self.rep_x0_var), ("y0", self.rep_y0_var), ("x1", self.rep_x1_var), ("y1", self.rep_y1_var)]:
            ttk.Label(r2, text=lbl).pack(side="left")
            ttk.Entry(r2, textvariable=var, width=4).pack(side="left", padx=(1, 4))
        ttk.Button(rep_lf, text="일괄 치환 실행", style="Accent.TButton", command=self._apply_replace_panel).pack(fill="x", pady=(5, 0))

        # 4-B. Scatter
        sc_lf = ttk.LabelFrame(t_util, text="자연스러운 무작위 흩뿌리기 (Scatter)", padding=6)
        sc_lf.pack(fill="x", pady=(0, 6))
        s1 = ttk.Frame(sc_lf)
        s1.pack(fill="x", pady=2)
        for lbl, var in [("x0", self.scat_x0_var), ("y0", self.scat_y0_var), ("x1", self.scat_x1_var), ("y1", self.scat_y1_var)]:
            ttk.Label(s1, text=lbl).pack(side="left")
            ttk.Entry(s1, textvariable=var, width=4).pack(side="left", padx=(1, 4))
        s_pick = ttk.Frame(sc_lf)
        s_pick.pack(fill="x", pady=2)
        ttk.Button(s_pick, text="전체 맵 범위", command=self._fill_scatter_full_map).pack(side="left", expand=True, fill="x", padx=1)
        ttk.Button(s_pick, text="📍 시작", command=lambda: self._start_pick_mode("scatter_start")).pack(side="left", padx=1)
        ttk.Button(s_pick, text="📍 끝", command=lambda: self._start_pick_mode("scatter_end")).pack(side="left", padx=1)

        s2 = ttk.Frame(sc_lf)
        s2.pack(fill="x", pady=2)
        ttk.Label(s2, text="밀도(%):").pack(side="left")
        ttk.Entry(s2, textvariable=self.scat_density_var, width=5).pack(side="left", padx=(2, 8))
        ttk.Label(s2, text="시드(선택):").pack(side="left")
        ttk.Entry(s2, textvariable=self.scat_seed_var, width=7).pack(side="left", padx=2)

        s3 = ttk.Frame(sc_lf)
        s3.pack(fill="x", pady=2)
        ttk.Checkbutton(s3, text="특정 타일 위에만 배치:", variable=self.scat_only_on_chk).pack(side="left")
        ttk.Entry(s3, textvariable=self.scat_only_on_var, width=5).pack(side="left", padx=3)

        s_btn = ttk.Frame(sc_lf)
        s_btn.pack(fill="x", pady=(4, 0))
        ttk.Button(s_btn, text="미리보기", command=self._preview_scatter_panel).pack(side="left", expand=True, fill="x", padx=(0, 3))
        ttk.Button(s_btn, text="흩뿌리기 적용", style="Accent.TButton", command=self._apply_scatter_panel).pack(side="left", expand=True, fill="x", padx=(3, 0))

        # 4-C. Stamp Buffer Controls
        st_lf = ttk.LabelFrame(t_util, text="영역 복사 / 스탬프", padding=6)
        st_lf.pack(fill="x")
        self.stamp_info_var = tk.StringVar(value="저장된 스탬프 없음 (상단 '스탬프 복사'로 드래그)")
        ttk.Label(st_lf, textvariable=self.stamp_info_var, style="Muted.TLabel", wraplength=275).pack(anchor="w", pady=(0, 4))
        st_b1 = ttk.Frame(st_lf)
        st_b1.pack(fill="x", pady=1)
        ttk.Button(st_b1, text="좌우 반전", command=self._stamp_flip_h).pack(side="left", expand=True, fill="x", padx=1)
        ttk.Button(st_b1, text="상하 반전", command=self._stamp_flip_v).pack(side="left", expand=True, fill="x", padx=1)
        ttk.Button(st_b1, text="90° 회전", command=self._stamp_rotate_cw).pack(side="left", expand=True, fill="x", padx=1)

    def _rebuild_curve_param_fields(self) -> None:
        for child in self.curve_params_frame.winfo_children():
            child.destroy()

        func_key = self._curve_label_to_key.get(self.curve_func_label_var.get(), "sine")
        self.curve_func_var.set(func_key)
        axis = self.curve_axis_var.get()
        meta = MAP_CURVE_FUNCTIONS[func_key]
        self.curve_formula_var.set(meta["formula_x"] if axis == "x" else meta["formula_y"])

        if func_key == "linear":
            specs = [
                ("기울기 a:", "a", "기준점 x0(y0):", "x0"),
                ("절편 b:", "b", None, None),
            ]
        elif func_key == "quadratic":
            specs = [
                ("곡률 a:", "a", "꼭짓점 h:", "h"),
                ("꼭짓점 k:", "k", None, None),
            ]
        elif func_key in ("sine", "cosine"):
            specs = [
                ("진폭 A:", "amp", "주기 P(타일):", "period"),
                ("중심선 k:", "k", "시작위상 φ°:", "phase"),
                ("원점 x0(y0):", "x0", None, None),
            ]
        else:  # ellipse
            specs = [
                ("중심 cx:", "cx", "중심 cy:", "cy"),
                ("반지름 rx:", "rx", "반지름 ry:", "ry"),
            ]

        for r, (l1, k1, l2, k2) in enumerate(specs):
            ttk.Label(self.curve_params_frame, text=l1).grid(row=r, column=0, sticky="w", padx=(0, 3), pady=2)
            ttk.Entry(self.curve_params_frame, textvariable=self.curve_param_vars[k1], width=7).grid(row=r, column=1, padx=(0, 8), pady=2)
            if l2 and k2:
                ttk.Label(self.curve_params_frame, text=l2).grid(row=r, column=2, sticky="w", padx=(0, 3), pady=2)
                ttk.Entry(self.curve_params_frame, textvariable=self.curve_param_vars[k2], width=7).grid(row=r, column=3, pady=2)

        if func_key == "ellipse":
            ttk.Checkbutton(self.curve_params_frame, text="원/타원 내부 채움 (Filled)", variable=self.curve_filled_var).grid(
                row=len(specs), column=0, columnspan=4, sticky="w", pady=(3, 0)
            )

    def _apply_curve_preset(self, preset: str) -> None:
        w = len(self.grid_data[0]) if self.grid_data else 24
        h = len(self.grid_data) if self.grid_data else 18
        cx, cy = w // 2, h // 2
        self.curve_axis_var.set("x")
        self.curve_fill_side_var.set("선만 그리기")
        self.curve_start_var.set("1")
        self.curve_end_var.set(str(max(1, w - 2)))
        if preset == "diag":
            self.curve_func_label_var.set(self._curve_key_to_label["linear"])
            self.curve_param_vars["a"].set(f"{(h - 4) / max(1, w - 4):.2f}")
            self.curve_param_vars["x0"].set("2")
            self.curve_param_vars["b"].set("2")
            self.curve_thick_var.set("2")
        elif preset == "arch":
            self.curve_func_label_var.set(self._curve_key_to_label["quadratic"])
            self.curve_param_vars["a"].set(f"{-4.0 / max(1, (w * 0.35) ** 2):.4f}")
            self.curve_param_vars["h"].set(str(cx))
            self.curve_param_vars["k"].set(str(max(2, cy - 3)))
            self.curve_thick_var.set("2")
        elif preset == "river":
            self.curve_func_label_var.set(self._curve_key_to_label["sine"])
            self.curve_param_vars["amp"].set(str(max(2, h // 5)))
            self.curve_param_vars["period"].set(str(max(8, int(w * 0.8))))
            self.curve_param_vars["k"].set(str(cy))
            self.curve_param_vars["phase"].set("0")
            self.curve_param_vars["x0"].set("1")
            self.curve_thick_var.set("3")
        elif preset == "plaza":
            self.curve_func_label_var.set(self._curve_key_to_label["ellipse"])
            self.curve_param_vars["cx"].set(str(cx))
            self.curve_param_vars["cy"].set(str(cy))
            self.curve_param_vars["rx"].set(str(max(3, min(w, h) // 4)))
            self.curve_param_vars["ry"].set(str(max(3, min(w, h) // 4)))
            self.curve_filled_var.set(True)
            self.curve_thick_var.set("1")
        self._rebuild_curve_param_fields()
        self._preview_curve_panel()

    def _start_pick_mode(self, target: str) -> None:
        self._pick_target = target
        labels = {
            "rect_origin": "📍 맵을 클릭해 직사각형 기준점 (X, Y)을 지정하세요 (ESC/우클릭 취소)",
            "line_start": "📍 맵을 클릭해 직선 시작점 (X0, Y0)을 지정하세요",
            "line_end": "📍 맵을 클릭해 직선 끝점 (X1, Y1)을 지정하세요",
            "curve_origin": "📍 맵을 클릭해 함수 기준점(꼭짓점/중심)을 지정하세요",
            "scatter_start": "📍 맵을 클릭해 흩뿌리기 시작 모서리 (x0, y0)를 지정하세요",
            "scatter_end": "📍 맵을 클릭해 흩뿌리기 끝 모서리 (x1, y1)를 지정하세요",
        }
        self.pick_banner_var.set(labels.get(target, "📍 맵에서 좌표를 클릭하세요"))
        self.app.set_status(self.pick_banner_var.get())

    def _cancel_pick_mode(self) -> None:
        self._pick_target = None
        self.pick_banner_var.set("")

    def _on_tool_mode_changed(self) -> None:
        self._cancel_pick_mode()
        self._drag_start = None
        self._drag_current = None
        self.clear_preview()
        mode = self.tool_mode.get()
        hints = {
            "brush": "브러시 모드: 좌클릭/드래그로 칠하기 (크기/대칭 적용)",
            "line": "직선 모드: 시작점에서 끝점까지 드래그하여 직선 배치",
            "rect": "직사각형 모드: 드래그하여 직사각형 배치 ('테두리만' 체크 가능)",
            "ellipse": "타원/원 모드: 드래그하여 타원·원 배치 ('테두리만' 체크 가능)",
            "fill": "채우기(Flood Fill) 모드: 인접한 동일 타일 영역을 한 번에 채움",
            "stamp_copy": "스탬프 복사 모드: 드래그하여 복사할 타일 블록 영역 선택",
            "stamp_paste": "스탬프 찍기 모드: 클릭하여 복사된 타일 블록을 배치",
        }
        self.app.set_status(hints.get(mode, ""))

    def refresh_tile_palette(self) -> None:
        for child in self.pal_inner.winfo_children():
            child.destroy()
        self.palette_buttons.clear()
        self.tile_specs = self.core.list_tiles()
        self.art_lookup = {e["art_id"]: e["path"] for e in self.core.list_art_mappings()}

        for t in self.tile_specs:
            tid = int(t["id"])
            art_path = self.art_lookup.get(int(t["art_id"]), "")
            photo = self.app.get_photo(art_path, 28, 28) if art_path else None
            walk_tag = "통행" if t.get("walkable", True) else "벽"
            text = f" [{tid:02d}] {t['name']} ({walk_tag})"
            btn = tk.Button(
                self.pal_inner, text=text, image=photo, compound="left", anchor="w",
                bg=BG_INPUT, fg=FG_TEXT, activebackground="#3b425e", activeforeground="#ffffff",
                relief="flat", padx=6, pady=4, width=220, font=("Malgun Gothic", 9),
                command=lambda _id=tid: self.select_tile(_id)
            )
            btn.image = photo  # keep reference
            btn.pack(fill="x", padx=4, pady=2)
            self.palette_buttons[tid] = btn

        self.select_tile(self.selected_tile_id if self.selected_tile_id in self.palette_buttons else 0)

    def select_tile(self, tile_id: int) -> None:
        self.selected_tile_id = tile_id
        for tid, btn in self.palette_buttons.items():
            if tid == tile_id:
                btn.configure(bg="#495782", fg=ACCENT)
            else:
                btn.configure(bg=BG_INPUT, fg=FG_TEXT)

    def refresh_map_list(self) -> None:
        maps = self.core.list_maps()
        labels = [f"{m['id']} — {m['name']} ({m['width']}x{m['height']})" for m in maps]
        self._map_ids = [m["id"] for m in maps]
        self.map_combo["values"] = labels
        if self.current_map_id in self._map_ids:
            idx = self._map_ids.index(self.current_map_id)
            self.map_combo.current(idx)
        elif self._map_ids:
            self.map_combo.current(0)
            self.load_selected_map()

    def load_selected_map(self) -> None:
        idx = self.map_combo.current()
        if idx < 0 or idx >= len(self._map_ids):
            return
        mid = self._map_ids[idx]
        loaded = self.core.load_map(mid)
        self.current_map_id = mid
        self.current_comments = loaded["comments"]
        self.grid_data = loaded["grid"]
        self.undo_stack.clear()
        self.redo_stack.clear()
        self.dirty = False
        self._preview_points = []
        self._cancel_pick_mode()

        # Sync sensible defaults for precision controls to current map size
        w, h = loaded["width"], loaded["height"]
        self.curve_start_var.set("1")
        self.curve_end_var.set(str(max(1, w - 2)))
        self.curve_param_vars["h"].set(str(w // 2))
        self.curve_param_vars["k"].set(str(h // 2))
        self.curve_param_vars["b"].set(str(h // 2))
        self.curve_param_vars["cx"].set(str(w // 2))
        self.curve_param_vars["cy"].set(str(h // 2))
        self._fill_scatter_full_map()

        self.redraw_canvas()
        self.app.set_status(f"맵 로드 완료: {mid} ({w}x{h})")

    def redraw_canvas(self) -> None:
        self.canvas.delete("all")
        self._tile_item_ids = []
        if not self.grid_data:
            return
        cs = int(self.cell_px.get())
        h = len(self.grid_data)
        w = len(self.grid_data[0])
        tile_map = {int(t["id"]): t for t in self.tile_specs}
        self.art_lookup = {e["art_id"]: e["path"] for e in self.core.list_art_mappings()}

        for y in range(h):
            row_ids = []
            for x in range(w):
                tid = self.grid_data[y][x]
                spec = tile_map.get(tid)
                art_path = self.art_lookup.get(int(spec["art_id"]), "") if spec else ""
                photo = self.app.get_photo(art_path, cs, cs) if art_path else None
                if photo:
                    item_id = self.canvas.create_image(x * cs, y * cs, anchor="nw", image=photo)
                else:
                    item_id = self.canvas.create_rectangle(x * cs, y * cs, (x + 1) * cs, (y + 1) * cs, fill="#553366", outline="")
                row_ids.append(item_id)
            self._tile_item_ids.append(row_ids)

        if self.show_grid_lines.get():
            for x in range(w + 1):
                self.canvas.create_line(x * cs, 0, x * cs, h * cs, fill="#262b3d")
            for y in range(h + 1):
                self.canvas.create_line(0, y * cs, w * cs, y * cs, fill="#262b3d")

        self.canvas.configure(scrollregion=(0, 0, w * cs, h * cs))
        if self._preview_points:
            self._render_preview_overlay(self._preview_points)

    def _event_to_tile(self, event) -> Optional[Tuple[int, int]]:
        if not self.grid_data:
            return None
        cs = int(self.cell_px.get())
        cx = int(self.canvas.canvasx(event.x) // cs)
        cy = int(self.canvas.canvasy(event.y) // cs)
        if 0 <= cy < len(self.grid_data) and 0 <= cx < len(self.grid_data[0]):
            return (cx, cy)
        return None

    def _push_undo(self) -> None:
        self.undo_stack.append(copy.deepcopy(self.grid_data))
        if len(self.undo_stack) > 40:
            self.undo_stack.pop(0)
        self.redo_stack.clear()

    def _paint_cell(self, x: int, y: int, tid: int) -> bool:
        if not (0 <= y < len(self.grid_data) and 0 <= x < len(self.grid_data[0])):
            return False
        if self.grid_data[y][x] == tid:
            return False
        self.grid_data[y][x] = tid
        self.dirty = True
        cs = int(self.cell_px.get())
        spec = next((t for t in self.tile_specs if int(t["id"]) == tid), None)
        art_path = self.art_lookup.get(int(spec["art_id"]), "") if spec else ""
        photo = self.app.get_photo(art_path, cs, cs) if art_path else None
        if photo and y < len(self._tile_item_ids) and x < len(self._tile_item_ids[y]):
            self.canvas.itemconfigure(self._tile_item_ids[y][x], image=photo)
        else:
            self.redraw_canvas()
        return True

    def _apply_points_to_canvas(self, points: List[Tuple[int, int]], tid: int, push_undo: bool = True) -> int:
        if not self.grid_data or not points:
            return 0
        if push_undo:
            self._push_undo()
        if len(points) > 450:
            changed = DesignerCore.apply_tile_points_to_grid(self.grid_data, points, tid)
            if changed > 0:
                self.dirty = True
                self.redraw_canvas()
            return changed
        changed = 0
        for x, y in points:
            if self._paint_cell(x, y, tid):
                changed += 1
        return changed

    def _render_preview_overlay(self, points: List[Tuple[int, int]], outline_color: str = "#f5c84c") -> None:
        self.canvas.delete("preview_overlay")
        if not self.grid_data or not points:
            return
        cs = int(self.cell_px.get())
        h = len(self.grid_data)
        w = len(self.grid_data[0])
        for x, y in points:
            if 0 <= x < w and 0 <= y < h:
                self.canvas.create_rectangle(
                    x * cs + 1,
                    y * cs + 1,
                    (x + 1) * cs - 1,
                    (y + 1) * cs - 1,
                    outline=outline_color,
                    width=2,
                    fill=outline_color,
                    stipple="gray25",
                    tags=("preview_overlay",),
                )

    def clear_preview(self) -> None:
        self._preview_points = []
        self.canvas.delete("preview_overlay")

    def _compute_drag_shape_points(self, start: Tuple[int, int], end: Tuple[int, int]) -> List[Tuple[int, int]]:
        if not self.grid_data:
            return []
        h = len(self.grid_data)
        w = len(self.grid_data[0])
        mode = self.tool_mode.get()
        thick = max(1, int(self.brush_size.get()))
        outline = bool(self.shape_outline.get())
        sym = self._get_symmetry_code()

        x0, y0 = start
        x1, y1 = end
        if mode == "line":
            pts = DesignerCore.compute_line_tiles(w, h, x0, y0, x1, y1, thickness=thick)
        elif mode == "rect":
            rx, ry = min(x0, x1), min(y0, y1)
            rw, rh = abs(x1 - x0) + 1, abs(y1 - y0) + 1
            pts = DesignerCore.compute_rect_tiles(w, h, rx, ry, rw, rh, anchor="top_left", outline=outline, thickness=thick)
        elif mode == "ellipse":
            cx = (x0 + x1) * 0.5
            cy = (y0 + y1) * 0.5
            rx = abs(x1 - x0) * 0.5
            ry = abs(y1 - y0) * 0.5
            pts = DesignerCore.compute_ellipse_tiles(w, h, cx, cy, rx, ry, filled=not outline, thickness=thick)
        elif mode == "stamp_copy":
            rx, ry = min(x0, x1), min(y0, y1)
            rw, rh = abs(x1 - x0) + 1, abs(y1 - y0) + 1
            return DesignerCore.compute_rect_tiles(w, h, rx, ry, rw, rh, anchor="top_left", outline=False)
        else:
            return []

        return DesignerCore.compute_symmetry_points(pts, w, h, symmetry=sym)

    def _compute_brush_points(self, x: int, y: int) -> List[Tuple[int, int]]:
        if not self.grid_data:
            return []
        h = len(self.grid_data)
        w = len(self.grid_data[0])
        pts = DesignerCore._stamp_points([(x, y)], w, h, thickness=max(1, int(self.brush_size.get())))
        return DesignerCore.compute_symmetry_points(pts, w, h, symmetry=self._get_symmetry_code())

    def _handle_pick_click(self, x: int, y: int) -> None:
        target = self._pick_target
        self._cancel_pick_mode()
        if target == "rect_origin":
            self.rect_x_var.set(str(x))
            self.rect_y_var.set(str(y))
            self._preview_rect_panel()
        elif target == "line_start":
            self.line_x0_var.set(str(x))
            self.line_y0_var.set(str(y))
            self._preview_line_panel()
        elif target == "line_end":
            self.line_x1_var.set(str(x))
            self.line_y1_var.set(str(y))
            self._preview_line_panel()
        elif target == "curve_origin":
            func_key = self.curve_func_var.get()
            axis = self.curve_axis_var.get()
            if func_key == "ellipse":
                self.curve_param_vars["cx"].set(str(x))
                self.curve_param_vars["cy"].set(str(y))
            elif func_key == "quadratic":
                self.curve_param_vars["h"].set(str(x if axis == "x" else y))
                self.curve_param_vars["k"].set(str(y if axis == "x" else x))
            elif func_key == "linear":
                self.curve_param_vars["x0"].set(str(x if axis == "x" else y))
                self.curve_param_vars["b"].set(str(y if axis == "x" else x))
            else:  # sine / cosine
                self.curve_param_vars["x0"].set(str(x if axis == "x" else y))
                self.curve_param_vars["k"].set(str(y if axis == "x" else x))
            self._preview_curve_panel()
        elif target == "scatter_start":
            self.scat_x0_var.set(str(x))
            self.scat_y0_var.set(str(y))
            self._preview_scatter_panel()
        elif target == "scatter_end":
            self.scat_x1_var.set(str(x))
            self.scat_y1_var.set(str(y))
            self._preview_scatter_panel()

    def _on_canvas_click(self, event) -> None:
        pos = self._event_to_tile(event)
        if not pos:
            return
        x, y = pos

        if self._pick_target is not None:
            self._handle_pick_click(x, y)
            return

        mode = self.tool_mode.get()
        if mode == "fill":
            self._push_undo()
            changed = DesignerCore.flood_fill_grid(self.grid_data, x, y, self.selected_tile_id)
            if changed > 0:
                self.dirty = True
                self.redraw_canvas()
                self.app.set_status(f"Flood Fill 완료: {changed}개 타일 변경 (타일 {self.selected_tile_id:02d})")
            else:
                self.undo_stack.pop()
            return

        if mode == "brush":
            self._push_undo()
            self._brush_dragging = True
            pts = self._compute_brush_points(x, y)
            for px, py in pts:
                self._paint_cell(px, py, self.selected_tile_id)
            return

        if mode == "stamp_paste":
            self._paste_stamp_at(x, y)
            return

        if mode in ("line", "rect", "ellipse", "stamp_copy"):
            self._drag_start = (x, y)
            self._drag_current = (x, y)
            pts = self._compute_drag_shape_points(self._drag_start, self._drag_current)
            color = "#54d9f7" if mode == "stamp_copy" else "#f5c84c"
            self._render_preview_overlay(pts, outline_color=color)

    def _on_canvas_drag(self, event) -> None:
        pos = self._event_to_tile(event)
        if not pos:
            return
        x, y = pos
        mode = self.tool_mode.get()

        if mode == "brush" and self._brush_dragging:
            pts = self._compute_brush_points(x, y)
            for px, py in pts:
                self._paint_cell(px, py, self.selected_tile_id)
            self.coord_label.configure(text=f"좌표: ({x}, {y}) | 브러시 {self.brush_size.get()}×{self.brush_size.get()}")
            return

        if mode in ("line", "rect", "ellipse", "stamp_copy") and self._drag_start is not None:
            self._drag_current = (x, y)
            pts = self._compute_drag_shape_points(self._drag_start, self._drag_current)
            color = "#54d9f7" if mode == "stamp_copy" else "#f5c84c"
            self._render_preview_overlay(pts, outline_color=color)
            dx = abs(x - self._drag_start[0]) + 1
            dy = abs(y - self._drag_start[1]) + 1
            self.coord_label.configure(
                text=f"드래그: ({self._drag_start[0]},{self._drag_start[1]})→({x},{y}) | {dx}×{dy} ({len(pts)}타일)"
            )

    def _on_canvas_release(self, event) -> None:
        mode = self.tool_mode.get()
        if mode == "brush":
            self._brush_dragging = False
            return

        if mode in ("line", "rect", "ellipse", "stamp_copy") and self._drag_start is not None:
            end = self._event_to_tile(event) or self._drag_current or self._drag_start
            start = self._drag_start
            self._drag_start = None
            self._drag_current = None
            self.canvas.delete("preview_overlay")

            if mode == "stamp_copy":
                self._copy_stamp_region(start, end)
                return

            pts = self._compute_drag_shape_points(start, end)
            changed = self._apply_points_to_canvas(pts, self.selected_tile_id, push_undo=True)
            self.app.set_status(
                f"{mode} 배치 완료: 대상 {len(pts)}칸 중 {changed}칸 변경 (타일 {self.selected_tile_id:02d})"
            )

    def _on_canvas_eyedrop(self, event) -> None:
        if self._pick_target is not None:
            self._cancel_pick_mode()
            self.app.set_status("좌표 지정 모드를 취소했습니다.")
            return
        pos = self._event_to_tile(event)
        if pos:
            tid = self.grid_data[pos[1]][pos[0]]
            self.select_tile(tid)
            self.app.set_status(f"스포이드 선택: 타일 {tid:02d} at ({pos[0]}, {pos[1]})")

    def _on_canvas_hover(self, event) -> None:
        pos = self._event_to_tile(event)
        if not pos:
            return
        x, y = pos
        tid = self.grid_data[y][x]
        self.coord_label.configure(text=f"좌표: ({x}, {y}) | 타일: {tid:02d}")

        # Show live brush / stamp footprint hover preview when no static precision preview is active
        if self._preview_points or self._drag_start is not None:
            return
        mode = self.tool_mode.get()
        if mode == "brush" and (int(self.brush_size.get()) > 1 or self._get_symmetry_code() != "none"):
            pts = self._compute_brush_points(x, y)
            self._render_preview_overlay(pts, outline_color="#7fc8ff")
        elif mode == "stamp_paste" and self._stamp_buffer:
            sh = len(self._stamp_buffer)
            sw = len(self._stamp_buffer[0]) if sh else 0
            pts = [(x + dx, y + dy) for dy in range(sh) for dx in range(sw)]
            self._render_preview_overlay(pts, outline_color="#54d9f7")
        else:
            self.canvas.delete("preview_overlay")

    def _on_canvas_leave(self, _event) -> None:
        if not self._preview_points and self._drag_start is None:
            self.canvas.delete("preview_overlay")

    # ------------------------------------------------------------------
    # Precision Panel Handlers (Rect, Line, Math Curve, Replace, Scatter)
    # ------------------------------------------------------------------
    def _compute_rect_panel_points(self) -> List[Tuple[int, int]]:
        if not self.grid_data:
            return []
        h, w = len(self.grid_data), len(self.grid_data[0])
        pts = DesignerCore.compute_rect_tiles(
            width=w,
            height=h,
            x=int(self.rect_x_var.get()),
            y=int(self.rect_y_var.get()),
            w=int(self.rect_w_var.get()),
            h=int(self.rect_h_var.get()),
            anchor=self.rect_anchor_var.get(),
            outline=bool(self.rect_outline_var.get()),
            thickness=max(1, int(self.rect_thick_var.get())),
        )
        if self.rect_sym_var.get():
            pts = DesignerCore.compute_symmetry_points(pts, w, h, symmetry=self._get_symmetry_code())
        return pts

    def _preview_rect_panel(self) -> None:
        try:
            pts = self._compute_rect_panel_points()
            self._preview_points = pts
            self._render_preview_overlay(pts, outline_color="#f5c84c")
            self.app.set_status(f"직사각형 미리보기: {len(pts)}칸 (기준: {self.rect_anchor_var.get()})")
        except Exception as e:
            messagebox.showerror("직사각형 입력 오류", str(e))

    def _apply_rect_panel(self) -> None:
        try:
            pts = self._compute_rect_panel_points()
            self.clear_preview()
            changed = self._apply_points_to_canvas(pts, self.selected_tile_id, push_undo=True)
            self.app.set_status(
                f"직사각형 배치 완료 ({self.rect_anchor_var.get()}): 대상 {len(pts)}칸 중 {changed}칸 변경"
            )
        except Exception as e:
            messagebox.showerror("직사각형 배치 오류", str(e))

    def _compute_line_panel_points(self) -> List[Tuple[int, int]]:
        if not self.grid_data:
            return []
        h, w = len(self.grid_data), len(self.grid_data[0])
        pts = DesignerCore.compute_line_tiles(
            width=w,
            height=h,
            x0=int(self.line_x0_var.get()),
            y0=int(self.line_y0_var.get()),
            x1=int(self.line_x1_var.get()),
            y1=int(self.line_y1_var.get()),
            thickness=max(1, int(self.line_thick_var.get())),
        )
        if self.line_sym_var.get():
            pts = DesignerCore.compute_symmetry_points(pts, w, h, symmetry=self._get_symmetry_code())
        return pts

    def _preview_line_panel(self) -> None:
        try:
            pts = self._compute_line_panel_points()
            self._preview_points = pts
            self._render_preview_overlay(pts, outline_color="#f5c84c")
            self.app.set_status(f"직선 미리보기: {len(pts)}칸")
        except Exception as e:
            messagebox.showerror("직선 입력 오류", str(e))

    def _apply_line_panel(self) -> None:
        try:
            pts = self._compute_line_panel_points()
            self.clear_preview()
            changed = self._apply_points_to_canvas(pts, self.selected_tile_id, push_undo=True)
            self.app.set_status(f"직선 배치 완료: 대상 {len(pts)}칸 중 {changed}칸 변경")
        except Exception as e:
            messagebox.showerror("직선 배치 오류", str(e))

    def _compute_curve_panel_points(self) -> List[Tuple[int, int]]:
        if not self.grid_data:
            return []
        h, w = len(self.grid_data), len(self.grid_data[0])
        func_key = self._curve_label_to_key.get(self.curve_func_label_var.get(), "sine")
        params: Dict[str, Any] = {
            "axis": self.curve_axis_var.get(),
            "start": float(self.curve_start_var.get()),
            "end": float(self.curve_end_var.get()),
            "fill_side": self._get_fill_side_code(),
            "filled": bool(self.curve_filled_var.get()),
        }
        for key, var in self.curve_param_vars.items():
            raw = var.get().strip()
            if raw != "":
                params[key] = float(raw)
        pts = DesignerCore.compute_curve_tiles(
            width=w,
            height=h,
            func_type=func_key,
            params=params,
            thickness=max(1, int(self.curve_thick_var.get())),
        )
        if self.curve_sym_var.get():
            pts = DesignerCore.compute_symmetry_points(pts, w, h, symmetry=self._get_symmetry_code())
        return pts

    def _preview_curve_panel(self) -> None:
        try:
            pts = self._compute_curve_panel_points()
            self._preview_points = pts
            self._render_preview_overlay(pts, outline_color="#6fe3c1")
            self.app.set_status(f"함수 곡선 미리보기 ({self.curve_func_label_var.get()}): {len(pts)}칸")
        except Exception as e:
            messagebox.showerror("함수 곡선 입력 오류", str(e))

    def _apply_curve_panel(self) -> None:
        try:
            pts = self._compute_curve_panel_points()
            self.clear_preview()
            changed = self._apply_points_to_canvas(pts, self.selected_tile_id, push_undo=True)
            self.app.set_status(
                f"함수 곡선 배치 완료 ({self.curve_func_label_var.get()}): 대상 {len(pts)}칸 중 {changed}칸 변경"
            )
        except Exception as e:
            messagebox.showerror("함수 곡선 배치 오류", str(e))

    def _apply_replace_panel(self) -> None:
        if not self.grid_data:
            return
        try:
            from_t = int(self.rep_from_var.get())
            to_t = int(self.rep_to_var.get())
            valid = {int(t["id"]) for t in self.tile_specs}
            if from_t not in valid or to_t not in valid:
                raise ValueError("존재하지 않는 타일 ID입니다. 타일 팔레트를 확인하세요.")
            rect = None
            if self.rep_use_rect_var.get():
                rect = (
                    int(self.rep_x0_var.get()),
                    int(self.rep_y0_var.get()),
                    int(self.rep_x1_var.get()),
                    int(self.rep_y1_var.get()),
                )
            self._push_undo()
            changed = DesignerCore.replace_tiles_in_grid(self.grid_data, from_t, to_t, rect=rect)
            if changed > 0:
                self.dirty = True
                self.redraw_canvas()
                self.app.set_status(f"일괄 치환 완료: 타일 {from_t:02d} → {to_t:02d} ({changed}칸 변경)")
            else:
                self.undo_stack.pop()
                self.app.set_status(f"치환 대상 타일({from_t:02d})이 없습니다.")
        except Exception as e:
            messagebox.showerror("일괄 치환 오류", str(e))

    def _fill_scatter_full_map(self) -> None:
        if not self.grid_data:
            return
        h, w = len(self.grid_data), len(self.grid_data[0])
        self.scat_x0_var.set("0")
        self.scat_y0_var.set("0")
        self.scat_x1_var.set(str(max(0, w - 1)))
        self.scat_y1_var.set(str(max(0, h - 1)))

    def _compute_scatter_panel_points(self) -> List[Tuple[int, int]]:
        if not self.grid_data:
            return []
        density_pct = float(self.scat_density_var.get())
        density = max(0.0, min(1.0, density_pct / 100.0))
        only_on = int(self.scat_only_on_var.get()) if self.scat_only_on_chk.get() else None
        seed_raw = self.scat_seed_var.get().strip()
        seed = int(seed_raw) if seed_raw != "" else None
        return DesignerCore.compute_scatter_tiles(
            self.grid_data,
            int(self.scat_x0_var.get()),
            int(self.scat_y0_var.get()),
            int(self.scat_x1_var.get()),
            int(self.scat_y1_var.get()),
            density=density,
            only_on_tile=only_on,
            seed=seed,
        )

    def _preview_scatter_panel(self) -> None:
        try:
            pts = self._compute_scatter_panel_points()
            self._preview_points = pts
            self._render_preview_overlay(pts, outline_color="#b48eff")
            self.app.set_status(f"흩뿌리기 미리보기: {len(pts)}칸 선택됨")
        except Exception as e:
            messagebox.showerror("흩뿌리기 입력 오류", str(e))

    def _apply_scatter_panel(self) -> None:
        try:
            pts = self._preview_points if self._preview_points else self._compute_scatter_panel_points()
            self.clear_preview()
            changed = self._apply_points_to_canvas(pts, self.selected_tile_id, push_undo=True)
            self.app.set_status(f"흩뿌리기 배치 완료: 대상 {len(pts)}칸 중 {changed}칸 변경")
        except Exception as e:
            messagebox.showerror("흩뿌리기 배치 오류", str(e))

    # ------------------------------------------------------------------
    # Stamp Copy / Paste / Transform Helpers
    # ------------------------------------------------------------------
    def _copy_stamp_region(self, start: Tuple[int, int], end: Tuple[int, int]) -> None:
        if not self.grid_data:
            return
        x0, x1 = min(start[0], end[0]), max(start[0], end[0])
        y0, y1 = min(start[1], end[1]), max(start[1], end[1])
        self._stamp_buffer = [
            [self.grid_data[y][x] for x in range(x0, x1 + 1)]
            for y in range(y0, y1 + 1)
        ]
        sw, sh = x1 - x0 + 1, y1 - y0 + 1
        self.stamp_info_var.set(f"스탬프 보관 중: {sw}×{sh} 타일 (클릭하여 찍기)")
        self.tool_mode.set("stamp_paste")
        self.app.set_status(f"스탬프 복사 완료 ({sw}×{sh}) — '스탬프 찍기' 모드로 자동 전환되었습니다.")

    def _paste_stamp_at(self, ox: int, oy: int) -> None:
        if not self.grid_data or not self._stamp_buffer:
            self.app.set_status("복사된 스탬프가 없습니다. 먼저 '스탬프 복사'로 영역을 드래그하세요.")
            return
        h, w = len(self.grid_data), len(self.grid_data[0])
        self._push_undo()
        changed = 0
        for dy, row in enumerate(self._stamp_buffer):
            for dx, tid in enumerate(row):
                tx, ty = ox + dx, oy + dy
                if 0 <= tx < w and 0 <= ty < h:
                    if self._paint_cell(tx, ty, tid):
                        changed += 1
        if changed == 0:
            self.undo_stack.pop()
        else:
            self.app.set_status(f"스탬프 배치 완료 at ({ox}, {oy}): {changed}칸 변경")

    def _stamp_flip_h(self) -> None:
        if not self._stamp_buffer:
            return
        self._stamp_buffer = [list(reversed(row)) for row in self._stamp_buffer]
        self.app.set_status("스탬프를 좌우 반전했습니다.")

    def _stamp_flip_v(self) -> None:
        if not self._stamp_buffer:
            return
        self._stamp_buffer = list(reversed(self._stamp_buffer))
        self.app.set_status("스탬프를 상하 반전했습니다.")

    def _stamp_rotate_cw(self) -> None:
        if not self._stamp_buffer:
            return
        sh = len(self._stamp_buffer)
        sw = len(self._stamp_buffer[0]) if sh else 0
        self._stamp_buffer = [
            [self._stamp_buffer[sh - 1 - r][c] for r in range(sh)]
            for c in range(sw)
        ]
        self.stamp_info_var.set(f"스탬프 보관 중: {sh}×{sw} 타일 (90° 회전됨)")
        self.app.set_status("스탬프를 시계 방향 90° 회전했습니다.")

    # ------------------------------------------------------------------
    # Undo / Redo / Shortcuts
    # ------------------------------------------------------------------
    def _is_map_tab_active_and_not_typing(self) -> bool:
        try:
            if self.app.notebook.index(self.app.notebook.select()) != 0:
                return False
            focus = self.app.focus_get()
            if isinstance(focus, (tk.Entry, ttk.Entry, tk.Text, ttk.Spinbox, ttk.Combobox)):
                return False
            return True
        except Exception:
            return False

    def _on_shortcut_undo(self, _event=None) -> None:
        if self._is_map_tab_active_and_not_typing():
            self.undo()

    def _on_shortcut_redo(self, _event=None) -> None:
        if self._is_map_tab_active_and_not_typing():
            self.redo()

    def _on_shortcut_escape(self, _event=None) -> None:
        try:
            if self.app.notebook.index(self.app.notebook.select()) == 0:
                self._cancel_pick_mode()
                self._drag_start = None
                self.clear_preview()
        except Exception:
            pass

    def undo(self) -> None:
        if not self.undo_stack:
            return
        self.redo_stack.append(copy.deepcopy(self.grid_data))
        if len(self.redo_stack) > 40:
            self.redo_stack.pop(0)
        self.grid_data = self.undo_stack.pop()
        self.dirty = True
        self.redraw_canvas()
        self.app.set_status(f"되돌리기 완료 (남은 Undo: {len(self.undo_stack)})")

    def redo(self) -> None:
        if not self.redo_stack:
            return
        self.undo_stack.append(copy.deepcopy(self.grid_data))
        self.grid_data = self.redo_stack.pop()
        self.dirty = True
        self.redraw_canvas()
        self.app.set_status(f"다시 실행 완료 (남은 Redo: {len(self.redo_stack)})")

    def save_current_map(self) -> None:
        if not self.current_map_id or not self.grid_data:
            return
        try:
            res = self.core.save_map_grid(self.current_map_id, self.grid_data, self.current_comments)
            self.dirty = False
            self.app.set_status(f"맵 저장 완료: {res['txt_path']} ({res['width']}x{res['height']})")
            messagebox.showinfo("맵 저장", f"저장 완료!\n{res['txt_path']} ({res['width']}x{res['height']})")
        except Exception as e:
            messagebox.showerror("저장 오류", str(e))

    def open_new_map_dialog(self) -> None:
        dlg = tk.Toplevel(self)
        dlg.title("새 맵 생성")
        dlg.configure(bg=BG_PANEL)
        dlg.geometry("360x300")
        dlg.transient(self.app)
        dlg.grab_set()

        fields = [
            ("맵 ID (영소문자/숫자/_):", tk.StringVar(value="new_dungeon")),
            ("맵 표시 이름:", tk.StringVar(value="신규 던전")),
            ("맵 유형 (town/field/boss):", tk.StringVar(value="field")),
            ("너비 (타일 수):", tk.StringVar(value="24")),
            ("높이 (타일 수):", tk.StringVar(value="18")),
            ("내부 기본 타일 ID:", tk.StringVar(value="0")),
            ("외곽 테두리 타일 ID:", tk.StringVar(value="6")),
        ]
        for idx, (label, var) in enumerate(fields):
            ttk.Label(dlg, text=label).grid(row=idx, column=0, sticky="w", padx=12, pady=5)
            ttk.Entry(dlg, textvariable=var, width=18).grid(row=idx, column=1, padx=10, pady=5)

        def submit():
            try:
                mid = fields[0][1].get().strip()
                res = self.core.create_map(
                    map_id=mid,
                    name=fields[1][1].get().strip(),
                    map_type=fields[2][1].get().strip(),
                    width=int(fields[3][1].get()),
                    height=int(fields[4][1].get()),
                    fill_tile=int(fields[5][1].get()),
                    border_tile=int(fields[6][1].get()),
                )
                self.current_map_id = mid
                self.refresh_map_list()
                self.load_selected_map()
                dlg.destroy()
                self.app.set_status(f"새 맵 생성 완료: {mid} ({res['width']}x{res['height']})")
            except Exception as e:
                messagebox.showerror("새 맵 생성 오류", str(e), parent=dlg)

        ttk.Button(dlg, text="생성", style="Accent.TButton", command=submit).grid(row=len(fields), column=0, columnspan=2, pady=12)

    def open_resize_dialog(self) -> None:
        if not self.current_map_id:
            return
        cur_w = len(self.grid_data[0]) if self.grid_data else 24
        cur_h = len(self.grid_data)
        nw = simpledialog.askinteger("맵 크기 조절", "새 너비 (4~128):", initialvalue=cur_w, minvalue=4, maxvalue=128, parent=self)
        if not nw:
            return
        nh = simpledialog.askinteger("맵 크기 조절", "새 높이 (4~128):", initialvalue=cur_h, minvalue=4, maxvalue=128, parent=self)
        if not nh:
            return
        try:
            self.core.resize_map(self.current_map_id, nw, nh, fill_tile=self.selected_tile_id)
            self.load_selected_map()
            self.refresh_map_list()
        except Exception as e:
            messagebox.showerror("크기 조절 오류", str(e))

    def validate_maps(self) -> None:
        res = self.core.validate_maps()
        if res["ok"]:
            messagebox.showinfo("맵 검증", f"모든 맵({res['checked_maps']}개) 검증 통과! 이상 없음.")
        else:
            messagebox.showwarning("맵 검증 이슈", "\n".join(res["issues"]))


# ======================================================================
# TAB 2: ART RESOURCE UPLOAD & GALLERY (아트 리소스 업로드)
# ======================================================================
class ArtUploadTab(ttk.Frame):
    def __init__(self, parent, app: DesignerApp):
        super().__init__(parent)
        self.app = app
        self.core = app.core
        self.cat_filter = tk.StringVar(value="all")
        self.src_file_var = tk.StringVar()
        self.up_cat_var = tk.StringVar(value="items")
        self.up_id_var = tk.StringVar()
        self.up_name_var = tk.StringVar()
        self.up_resize_var = tk.StringVar()
        self.up_concept_var = tk.StringVar()
        self.up_req_var = tk.StringVar(value="(연결 안함)")
        self.up_overwrite_var = tk.BooleanVar(value=False)

        self._build_ui()
        self.refresh_all()

    def _build_ui(self) -> None:
        paned = ttk.PanedWindow(self, orient="horizontal")
        paned.pack(fill="both", expand=True, padx=8, pady=8)

        # Left: Mapped Art Gallery
        left = ttk.Frame(paned)
        paned.add(left, weight=3)

        top_l = ttk.Frame(left)
        top_l.pack(fill="x", pady=(0, 6))
        ttk.Label(top_l, text="등록된 아트 리소스 (data/art_mapping.txt)", style="Header.TLabel").pack(side="left")
        ttk.Combobox(
            top_l, state="readonly", width=12,
            values=["all"] + list(ART_CATEGORIES.keys()), textvariable=self.cat_filter
        ).pack(side="right", padx=4)
        self.cat_filter.trace_add("write", lambda *_: self.refresh_tree())
        ttk.Button(top_l, text="무결성 검증", command=self.verify_art).pack(side="right", padx=4)

        cols = ("art_id", "category", "size", "status", "path")
        self.tree = ttk.Treeview(left, columns=cols, show="headings", selectmode="browse")
        for col, title, w in [
            ("art_id", "Art ID", 65), ("category", "카테고리", 90),
            ("size", "규격", 80), ("status", "상태", 65), ("path", "상대 경로", 290)
        ]:
            self.tree.heading(col, text=title)
            self.tree.column(col, width=w, anchor="w" if col == "path" else "center")
        self.tree.pack(fill="both", expand=True)
        self.tree.bind("<<TreeviewSelect>>", self._on_select_existing)

        self.gallery_preview = tk.Label(left, bg="#12141c", fg=FG_MUTED, text="항목을 선택하면 이미지 미리보기가 표시됩니다.", height=9)
        self.gallery_preview.pack(fill="x", pady=(6, 0))

        # Right: Upload Form
        right = ttk.Frame(paned, padding=12)
        paned.add(right, weight=2)

        ttk.Label(right, text="신규 / 교체 아트 리소스 업로드", style="Header.TLabel").pack(anchor="w", pady=(0, 8))

        file_row = ttk.Frame(right)
        file_row.pack(fill="x", pady=4)
        ttk.Entry(file_row, textvariable=self.src_file_var).pack(side="left", fill="x", expand=True, padx=(0, 6))
        ttk.Button(file_row, text="이미지 선택...", command=self.browse_image).pack(side="right")

        self.upload_preview = tk.Label(right, bg="#12141c", fg=FG_MUTED, text="업로드할 이미지 미리보기", height=8)
        self.upload_preview.pack(fill="x", pady=6)

        form = ttk.Frame(right)
        form.pack(fill="x", pady=4)
        form.columnconfigure(1, weight=1)

        ttk.Label(form, text="카테고리:").grid(row=0, column=0, sticky="w", pady=4)
        cat_cb = ttk.Combobox(form, state="readonly", values=list(ART_CATEGORIES.keys()), textvariable=self.up_cat_var)
        cat_cb.grid(row=0, column=1, sticky="ew", padx=6, pady=4)
        cat_cb.bind("<<ComboboxSelected>>", lambda _e: self._suggest_id())

        ttk.Label(form, text="Art ID (비우면 자동):").grid(row=1, column=0, sticky="w", pady=4)
        id_row = ttk.Frame(form)
        id_row.grid(row=1, column=1, sticky="ew", padx=6, pady=4)
        ttk.Entry(id_row, textvariable=self.up_id_var, width=10).pack(side="left")
        ttk.Button(id_row, text="자동 추천", command=self._suggest_id).pack(side="left", padx=6)

        ttk.Label(form, text="저장 파일명 (확장자 생략 가능):").grid(row=2, column=0, sticky="w", pady=4)
        ttk.Entry(form, textvariable=self.up_name_var).grid(row=2, column=1, sticky="ew", padx=6, pady=4)

        ttk.Label(form, text="리사이즈 (선택, 예 32x32):").grid(row=3, column=0, sticky="w", pady=4)
        ttk.Entry(form, textvariable=self.up_resize_var).grid(row=3, column=1, sticky="ew", padx=6, pady=4)

        ttk.Label(form, text="아트 컨셉 설명:").grid(row=4, column=0, sticky="w", pady=4)
        ttk.Entry(form, textvariable=self.up_concept_var).grid(row=4, column=1, sticky="ew", padx=6, pady=4)

        ttk.Label(form, text="요구사항 완료 연결:").grid(row=5, column=0, sticky="w", pady=4)
        self.req_combo = ttk.Combobox(form, state="readonly", textvariable=self.up_req_var)
        self.req_combo.grid(row=5, column=1, sticky="ew", padx=6, pady=4)

        ttk.Checkbutton(right, text="기존 동일 Art ID 덮어쓰기 허용", variable=self.up_overwrite_var).pack(anchor="w", pady=6)
        ttk.Button(right, text="업로드 및 art_mapping.txt 등록", style="Accent.TButton", command=self.do_upload).pack(fill="x", pady=8)

    def refresh_all(self) -> None:
        self.refresh_tree()
        pending = self.core.list_art_requests(status="pending")
        vals = ["(연결 안함)"] + [f"{r['request_id']} — {r['title']} ({r['category']})" for r in pending]
        self.req_combo["values"] = vals
        if self.up_req_var.get() not in vals:
            self.up_req_var.set("(연결 안함)")
        if not self.up_id_var.get():
            self._suggest_id()

    def refresh_tree(self) -> None:
        for row in self.tree.get_children():
            self.tree.delete(row)
        fcat = self.cat_filter.get()
        for e in self.core.list_art_mappings():
            if fcat != "all" and e["category"] != fcat:
                continue
            self.tree.insert("", "end", values=(
                e["art_id"], e["category"], e["size"] or "-",
                "OK" if e["exists"] else "MISSING", e["path"]
            ))

    def _suggest_id(self) -> None:
        try:
            nid = self.core.suggest_next_art_id(self.up_cat_var.get())
            self.up_id_var.set(str(nid))
        except Exception:
            pass

    def _on_select_existing(self, _event=None) -> None:
        sel = self.tree.selection()
        if not sel:
            return
        vals = self.tree.item(sel[0], "values")
        rel_path = vals[4]
        photo = self.app.get_photo(rel_path, 128, 128, force_reload=True)
        if photo:
            self.gallery_preview.configure(image=photo, text="")
            self.gallery_preview.image = photo
        else:
            self.gallery_preview.configure(image="", text=f"파일 없음: {rel_path}")

    def browse_image(self) -> None:
        path = filedialog.askopenfilename(
            title="업로드할 아트 이미지 선택",
            filetypes=[("Image files", "*.png *.jpg *.jpeg *.bmp *.webp"), ("All files", "*.*")]
        )
        if not path:
            return
        self.src_file_var.set(path)
        if not self.up_name_var.get():
            self.up_name_var.set(Path(path).stem)
        photo = self.app.get_photo(path, 128, 128, force_reload=True)
        if photo:
            self.upload_preview.configure(image=photo, text="")
            self.upload_preview.image = photo

    def do_upload(self) -> None:
        src = self.src_file_var.get().strip()
        if not src:
            messagebox.showwarning("입력 필요", "업로드할 이미지 파일을 선택해 주세요.")
            return
        try:
            art_id = int(self.up_id_var.get().strip()) if self.up_id_var.get().strip() else None
            req_val = self.up_req_var.get()
            fulfill_id = req_val.split(" — ")[0] if req_val and req_val.startswith("REQ-") else None
            res = self.core.upload_art_resource(
                source_file=src,
                category=self.up_cat_var.get(),
                art_id=art_id,
                target_name=self.up_name_var.get().strip() or None,
                resize=self.up_resize_var.get().strip() or None,
                concept=self.up_concept_var.get().strip(),
                fulfill_request_id=fulfill_id,
                overwrite=self.up_overwrite_var.get(),
            )
            self.refresh_all()
            self.app.tab_map.refresh_tile_palette()
            self.app.set_status(f"아트 업로드 완료: Art ID {res['art_id']} -> {res['path']} ({res['size']})")
            messagebox.showinfo("업로드 성공", f"Art ID: {res['art_id']}\n경로: {res['path']}\n규격: {res['size']}")
            self.up_name_var.set("")
            self.up_concept_var.set("")
            self._suggest_id()
        except Exception as e:
            messagebox.showerror("업로드 오류", str(e))

    def verify_art(self) -> None:
        res = self.core.verify_art_resources()
        if res["ok"]:
            messagebox.showinfo("아트 무결성 검증", f"총 {res['total']}개 매핑 리소스 모두 정상 존재!")
        else:
            lines = [f"Art ID {m['art_id']}: {m['path']}" for m in res["missing"]]
            messagebox.showwarning("누락된 아트 파일", "\n".join(lines))


# ======================================================================
# TAB 3: ART RESOURCE REQUIREMENTS QUEUE (아트리소스 요구사항 기록)
# ======================================================================
class ArtRequestTab(ttk.Frame):
    def __init__(self, parent, app: DesignerApp):
        super().__init__(parent)
        self.app = app
        self.core = app.core
        self.status_filter = tk.StringVar(value="pending")
        self.search_var = tk.StringVar()
        self.selected_req_id: Optional[str] = None

        self.f_title = tk.StringVar()
        self.f_cat = tk.StringVar(value="monsters")
        self.f_size = tk.StringVar(value="160x40")
        self.f_art_id = tk.StringVar()
        self.f_path = tk.StringVar()
        self.f_status = tk.StringVar(value="pending")

        # AI image generation settings (loaded from .gitignore'd art_staging/.art_gen_config.json)
        cfg = self.core.load_art_gen_config()
        self._prov_label_to_id = {meta["label"]: pid for pid, meta in ART_GEN_PROVIDERS.items()}
        self._prov_id_to_label = {pid: meta["label"] for pid, meta in ART_GEN_PROVIDERS.items()}
        init_pid = cfg.get("provider", "gemini_image")
        if init_pid not in ART_GEN_PROVIDERS:
            init_pid = "gemini_image"

        self.gen_provider_label = tk.StringVar(value=self._prov_id_to_label[init_pid])
        self.gen_model_var = tk.StringVar(value=cfg.get("model") or ART_GEN_PROVIDERS[init_pid]["default_model"])
        self.gen_api_key_var = tk.StringVar(value=cfg.get("api_keys", {}).get(init_pid, ""))
        self.gen_show_key_var = tk.BooleanVar(value=False)
        self.gen_endpoint_var = tk.StringVar(value=cfg.get("endpoint", ""))
        self.gen_variants_var = tk.IntVar(value=int(cfg.get("variants", 3)))
        self.gen_remove_bg_var = tk.BooleanVar(value=bool(cfg.get("remove_bg", True)))
        self.gen_style_var = tk.StringVar(value=cfg.get("extra_style", ""))
        self.gen_key_status_var = tk.StringVar(value="")
        self.gen_progress_text = tk.StringVar(value="대기 중 — 생성된 시안은 art_staging/에 저장되어 탭 9에서 검토·승격할 수 있습니다.")
        self._gen_thread: Optional[threading.Thread] = None
        self._gen_cancel_event = threading.Event()
        self._gen_running = False

        self._build_ui()
        self._refresh_gen_key_hint()
        self.refresh_requests()

    def _current_provider_id(self) -> str:
        return self._prov_label_to_id.get(self.gen_provider_label.get(), "gemini_image")

    def _build_ui(self) -> None:
        top = ttk.Frame(self, padding=(8, 6))
        top.pack(fill="x")
        ttk.Label(top, text="상태 필터:").pack(side="left")
        for val, label in [("all", "전체"), ("pending", "요구됨 (pending)"), ("fulfilled", "완료 (fulfilled)"), ("cancelled", "취소")]:
            ttk.Radiobutton(top, text=label, variable=self.status_filter, value=val, command=self.refresh_requests).pack(side="left", padx=4)

        ttk.Label(top, text="  검색:").pack(side="left", padx=(12, 4))
        s_ent = ttk.Entry(top, textvariable=self.search_var, width=24)
        s_ent.pack(side="left")
        self.search_var.trace_add("write", lambda *_: self.refresh_requests())

        ttk.Button(top, text="LLM용 Pending JSON 미리보기", command=self.show_pending_json).pack(side="right", padx=4)

        paned = ttk.PanedWindow(self, orient="horizontal")
        paned.pack(fill="both", expand=True, padx=8, pady=(0, 6))

        # Left Table
        left = ttk.Frame(paned)
        paned.add(left, weight=3)
        cols = ("req_id", "status", "category", "title", "art_id", "size")
        self.tree = ttk.Treeview(left, columns=cols, show="headings", selectmode="browse")
        for col, title, w in [
            ("req_id", "요청 ID", 80), ("status", "상태", 80), ("category", "카테고리", 85),
            ("title", "제목", 180), ("art_id", "권장ID", 65), ("size", "규격", 80)
        ]:
            self.tree.heading(col, text=title)
            self.tree.column(col, width=w, anchor="w" if col == "title" else "center")
        self.tree.pack(fill="both", expand=True)
        self.tree.bind("<<TreeviewSelect>>", self._on_select)

        # Right Form
        right = ttk.Frame(paned, padding=10)
        paned.add(right, weight=2)
        ttk.Label(right, text="아트 리소스 요구사항 등록 / 편집", style="Header.TLabel").pack(anchor="w", pady=(0, 4))
        ttk.Label(
            right,
            text="※ 'pending' 항목을 등록한 뒤 아래 AI 이미지 생성 패널에서 시안(A/B/C)을 생성하고 탭 9에서 검토·승격할 수 있습니다.",
            style="Muted.TLabel", wraplength=420
        ).pack(anchor="w", pady=(0, 6))

        form = ttk.Frame(right)
        form.pack(fill="x")
        form.columnconfigure(1, weight=1)

        ttk.Label(form, text="제목:").grid(row=0, column=0, sticky="w", pady=3)
        ttk.Entry(form, textvariable=self.f_title).grid(row=0, column=1, sticky="ew", padx=6, pady=3)

        ttk.Label(form, text="카테고리:").grid(row=1, column=0, sticky="w", pady=3)
        cat_cb = ttk.Combobox(form, state="readonly", values=list(ART_CATEGORIES.keys()), textvariable=self.f_cat)
        cat_cb.grid(row=1, column=1, sticky="ew", padx=6, pady=3)
        cat_cb.bind("<<ComboboxSelected>>", self._on_cat_change)

        ttk.Label(form, text="권장 규격:").grid(row=2, column=0, sticky="w", pady=3)
        ttk.Entry(form, textvariable=self.f_size).grid(row=2, column=1, sticky="ew", padx=6, pady=3)

        ttk.Label(form, text="권장 Art ID (선택):").grid(row=3, column=0, sticky="w", pady=3)
        ttk.Entry(form, textvariable=self.f_art_id).grid(row=3, column=1, sticky="ew", padx=6, pady=3)

        ttk.Label(form, text="예정 경로 (선택):").grid(row=4, column=0, sticky="w", pady=3)
        ttk.Entry(form, textvariable=self.f_path).grid(row=4, column=1, sticky="ew", padx=6, pady=3)

        ttk.Label(form, text="상태:").grid(row=5, column=0, sticky="w", pady=3)
        ttk.Combobox(form, state="readonly", values=["pending", "fulfilled", "cancelled"], textvariable=self.f_status).grid(row=5, column=1, sticky="ew", padx=6, pady=3)

        ttk.Label(right, text="필요한 아트 리소스 설명 (이미지 생성용 프롬프트):").pack(anchor="w", pady=(6, 2))
        self.prompt_text = tk.Text(right, height=4, bg=BG_INPUT, fg=FG_TEXT, insertbackground=FG_TEXT, font=("Malgun Gothic", 10))
        self.prompt_text.pack(fill="both", expand=True, pady=(0, 6))

        btns = ttk.Frame(right)
        btns.pack(fill="x")
        ttk.Button(btns, text="신규 등록 (pending)", style="Accent.TButton", command=self.add_new).pack(side="left", padx=3)
        ttk.Button(btns, text="선택 항목 수정 저장", command=self.save_edit).pack(side="left", padx=3)
        ttk.Button(btns, text="입력 초기화", command=self.clear_form).pack(side="left", padx=3)
        ttk.Button(btns, text="삭제", command=self.delete_selected).pack(side="right", padx=3)

        # Bottom Panel: AI Image Generation Model Bridge (Pending -> art_staging/ -> Tab 9 Review)
        gen_box = ttk.LabelFrame(self, text="  AI 이미지 생성 모델 연동 (Pending 요구사항 → art_staging 시안 자동 생성)  ", padding=(10, 6))
        gen_box.pack(fill="x", padx=8, pady=(0, 8))

        # Row 1: Provider, Model, Variants, Remove BG
        r1 = ttk.Frame(gen_box)
        r1.pack(fill="x", pady=2)
        ttk.Label(r1, text="생성 모델:").pack(side="left", padx=(0, 4))
        prov_cb = ttk.Combobox(
            r1, state="readonly", width=34,
            values=list(self._prov_label_to_id.keys()),
            textvariable=self.gen_provider_label,
        )
        prov_cb.pack(side="left", padx=(0, 10))
        prov_cb.bind("<<ComboboxSelected>>", self._on_provider_changed)

        ttk.Label(r1, text="모델 ID:").pack(side="left", padx=(0, 4))
        ttk.Entry(r1, textvariable=self.gen_model_var, width=26).pack(side="left", padx=(0, 10))

        ttk.Label(r1, text="시안 수(A/B/C):").pack(side="left", padx=(0, 4))
        ttk.Spinbox(r1, from_=1, to=6, width=4, textvariable=self.gen_variants_var).pack(side="left", padx=(0, 10))

        ttk.Checkbutton(r1, text="투명 배경 자동 제거 (RGBA)", variable=self.gen_remove_bg_var).pack(side="left", padx=4)

        # Row 2: API Key, Endpoint, Save Local Config
        r2 = ttk.Frame(gen_box)
        r2.pack(fill="x", pady=2)
        ttk.Label(r2, text="API 키:").pack(side="left", padx=(0, 4))
        self.api_key_entry = ttk.Entry(r2, textvariable=self.gen_api_key_var, width=32, show="*")
        self.api_key_entry.pack(side="left", padx=(0, 4))
        ttk.Checkbutton(r2, text="보기", variable=self.gen_show_key_var, command=self._toggle_api_key_visibility).pack(side="left", padx=(0, 8))

        ttk.Label(r2, text="엔드포인트(선택):").pack(side="left", padx=(0, 4))
        ttk.Entry(r2, textvariable=self.gen_endpoint_var, width=34).pack(side="left", padx=(0, 8))

        ttk.Button(r2, text="로컬 설정 저장", command=self._save_gen_config).pack(side="left", padx=3)
        ttk.Label(r2, textvariable=self.gen_key_status_var, style="Muted.TLabel").pack(side="left", padx=(8, 0))

        # Row 3: Extra Style + Action Buttons
        r3 = ttk.Frame(gen_box)
        r3.pack(fill="x", pady=(4, 2))
        ttk.Label(r3, text="추가 스타일 지시:").pack(side="left", padx=(0, 4))
        ttk.Entry(r3, textvariable=self.gen_style_var, width=34).pack(side="left", fill="x", expand=True, padx=(0, 8))

        self.btn_gen_selected = ttk.Button(r3, text="선택 항목 시안 생성", style="Accent.TButton", command=self.generate_selected_request)
        self.btn_gen_selected.pack(side="left", padx=3)
        self.btn_gen_all = ttk.Button(r3, text="전체 Pending 일괄 생성", command=self.generate_all_pending)
        self.btn_gen_all.pack(side="left", padx=3)
        self.btn_gen_cancel = ttk.Button(r3, text="중지", state="disabled", command=self.cancel_generation)
        self.btn_gen_cancel.pack(side="left", padx=3)
        ttk.Button(r3, text="시안 검토 탭(탭 9) 열기 ▶", command=self._open_stage_review_tab).pack(side="right", padx=3)

        # Row 4: Progress bar + status
        r4 = ttk.Frame(gen_box)
        r4.pack(fill="x", pady=(4, 0))
        self.gen_pbar = ttk.Progressbar(r4, mode="determinate", length=220)
        self.gen_pbar.pack(side="left", padx=(0, 10))
        ttk.Label(r4, textvariable=self.gen_progress_text, foreground="#8cd4ff").pack(side="left", fill="x", expand=True)

    def _toggle_api_key_visibility(self) -> None:
        self.api_key_entry.configure(show="" if self.gen_show_key_var.get() else "*")

    def _on_provider_changed(self, _e=None) -> None:
        pid = self._current_provider_id()
        meta = ART_GEN_PROVIDERS[pid]
        cfg = self.core.load_art_gen_config()
        self.gen_model_var.set(meta["default_model"])
        self.gen_api_key_var.set(cfg.get("api_keys", {}).get(pid, ""))
        if pid == "sd_webui" and not self.gen_endpoint_var.get().strip():
            self.gen_endpoint_var.set(meta["default_endpoint"])
        elif pid != "sd_webui":
            self.gen_endpoint_var.set("")
        self._refresh_gen_key_hint()

    def _refresh_gen_key_hint(self) -> None:
        pid = self._current_provider_id()
        meta = ART_GEN_PROVIDERS[pid]
        if not meta["requires_key"]:
            self.gen_key_status_var.set("API 키 불필요")
            return
        resolved = self.core.resolve_art_gen_api_key(pid, self.gen_api_key_var.get())
        if resolved:
            self.gen_key_status_var.set("API 키 확인됨 (준비 완료)")
        else:
            envs = "/".join(meta["env_keys"])
            self.gen_key_status_var.set(f"API 키 필요 ({envs} 또는 좌측 입력)")

    def _save_gen_config(self) -> None:
        pid = self._current_provider_id()
        self.core.save_art_gen_config({
            "provider": pid,
            "model": self.gen_model_var.get().strip(),
            "endpoint": self.gen_endpoint_var.get().strip(),
            "variants": max(1, min(6, int(self.gen_variants_var.get()))),
            "remove_bg": bool(self.gen_remove_bg_var.get()),
            "extra_style": self.gen_style_var.get().strip(),
            "api_keys": {pid: self.gen_api_key_var.get().strip()},
        })
        self._refresh_gen_key_hint()
        self.app.set_status("AI 이미지 생성 설정을 로컬(art_staging/.art_gen_config.json)에 저장했습니다.")

    def _set_gen_busy(self, busy: bool) -> None:
        self._gen_running = busy
        state_idle = "disabled" if busy else "normal"
        self.btn_gen_selected.configure(state=state_idle)
        self.btn_gen_all.configure(state=state_idle)
        self.btn_gen_cancel.configure(state="normal" if busy else "disabled")

    def _start_generation_job(self, req_ids: Optional[List[str]]) -> None:
        if self._gen_running:
            messagebox.showinfo("생성 진행 중", "이미 이미지 생성 작업이 진행 중입니다.")
            return
        pid = self._current_provider_id()
        meta = ART_GEN_PROVIDERS[pid]
        api_key = self.core.resolve_art_gen_api_key(pid, self.gen_api_key_var.get())
        if meta["requires_key"] and not api_key:
            envs = " / ".join(meta["env_keys"])
            messagebox.showwarning(
                "API 키 필요",
                f"선택한 모델({meta['label']})은 API 키가 필요합니다.\n좌측 API 키 칸에 입력하거나 환경변수({envs})를 설정해 주세요.\n(API 없이 테스트하려면 '오프라인 시뮬레이터 (dry_run)'을 선택하세요.)",
            )
            return

        targets = req_ids if req_ids else [r["request_id"] for r in self.core.list_art_requests("pending")]
        if not targets:
            messagebox.showinfo("대상 없음", "생성할 pending 상태의 아트 요구사항이 없습니다.")
            return

        variants = max(1, min(6, int(self.gen_variants_var.get())))
        model = self.gen_model_var.get().strip() or meta["default_model"]
        endpoint = self.gen_endpoint_var.get().strip()
        remove_bg = bool(self.gen_remove_bg_var.get())
        extra_style = self.gen_style_var.get().strip()

        self._gen_cancel_event.clear()
        self._set_gen_busy(True)
        self.gen_pbar.configure(maximum=max(1, len(targets) * variants), value=0)
        self.gen_progress_text.set(f"생성 시작: {len(targets)}건 × {variants}안 ({pid} / {model})...")

        def _worker():
            def _progress(msg: str, cur: int, tot: int):
                def _ui_upd():
                    self.gen_pbar.configure(maximum=max(1, tot), value=cur)
                    self.gen_progress_text.set(msg)
                    self.app.set_status(msg)
                self.after(0, _ui_upd)

            try:
                res = self.core.generate_pending_art_requests(
                    request_ids=targets,
                    provider=pid,
                    model=model,
                    api_key=api_key,
                    endpoint=endpoint,
                    variants=variants,
                    remove_bg=remove_bg,
                    extra_style=extra_style,
                    progress_callback=_progress,
                    cancel_event=self._gen_cancel_event,
                )
            except Exception as exc:
                res = {"ok": False, "requested_count": len(targets), "succeeded_count": 0, "failed_count": len(targets), "results": [], "fatal_error": str(exc)}

            def _done():
                self._set_gen_busy(False)
                self.refresh_requests()
                if hasattr(self.app, "tab_stage"):
                    self.app.tab_stage.reload_all()
                if res.get("fatal_error"):
                    self.gen_progress_text.set(f"생성 오류: {res['fatal_error']}")
                    messagebox.showerror("이미지 생성 오류", res["fatal_error"])
                    return
                ok_cnt = res.get("succeeded_count", 0)
                req_cnt = res.get("requested_count", 0)
                errs = []
                for item in res.get("results", []):
                    for e in item.get("errors", []):
                        errs.append(f"{item['request_id']}: {e}")
                summary = f"생성 완료: {ok_cnt}/{req_cnt}건 시안 스테이징 등록 완료 (탭 9 '아트 시안 검토'에서 확인)"
                self.gen_progress_text.set(summary)
                self.app.set_status(summary)
                if errs:
                    messagebox.showwarning("일부 생성 오류", summary + "\n\n오류 내역:\n" + "\n".join(errs[:8]))
                elif ok_cnt > 0:
                    if messagebox.askyesno("시안 생성 완료", f"{ok_cnt}건의 시안(preview_sheet.png)을 생성했습니다!\n지금 '9. 아트 시안 검토' 탭으로 이동해 확인하시겠습니까?"):
                        self._open_stage_review_tab()

            self.after(0, _done)

        self._gen_thread = threading.Thread(target=_worker, daemon=True)
        self._gen_thread.start()

    def generate_selected_request(self) -> None:
        if not self.selected_req_id:
            messagebox.showwarning("선택 필요", "먼저 왼쪽 목록에서 시안을 생성할 pending 항목을 선택하세요.")
            return
        self._start_generation_job([self.selected_req_id])

    def generate_all_pending(self) -> None:
        pending = self.core.list_art_requests("pending")
        if not pending:
            messagebox.showinfo("대상 없음", "현재 pending 상태인 아트 요구사항이 없습니다.")
            return
        if not messagebox.askyesno(
            "전체 Pending 일괄 생성",
            f"현재 pending 상태인 {len(pending)}건에 대해 각 {self.gen_variants_var.get()}안씩 이미지를 생성할까요?\n(생성된 시안은 정식 assets/를 덮어쓰지 않고 art_staging/에 안전하게 보관됩니다.)",
        ):
            return
        self._start_generation_job([r["request_id"] for r in pending])

    def cancel_generation(self) -> None:
        self._gen_cancel_event.set()
        self.gen_progress_text.set("중지 요청됨 — 현재 진행 중인 요청 종료 후 멈춥니다...")

    def _open_stage_review_tab(self) -> None:
        if hasattr(self.app, "tab_stage"):
            self.app.tab_stage.reload_all()
        self.app.notebook.select(8)

    def _on_cat_change(self, _e=None) -> None:
        cat = self.f_cat.get()
        if cat in ART_CATEGORIES:
            self.f_size.set(ART_CATEGORIES[cat][3])

    def refresh_requests(self) -> None:
        for row in self.tree.get_children():
            self.tree.delete(row)
        q = self.search_var.get().strip().lower()
        reqs = self.core.list_art_requests(status=self.status_filter.get())
        for r in reqs:
            if q and q not in json.dumps(r, ensure_ascii=False).lower():
                continue
            self.tree.insert("", "end", iid=r["request_id"], values=(
                r["request_id"], r["status"], r["category"], r["title"],
                r.get("suggested_art_id", ""), r.get("size", "")
            ))

    def _on_select(self, _e=None) -> None:
        sel = self.tree.selection()
        if not sel:
            return
        rid = sel[0]
        rec = next((r for r in self.core.list_art_requests("all") if r["request_id"] == rid), None)
        if not rec:
            return
        self.selected_req_id = rid
        self.f_title.set(rec.get("title", ""))
        self.f_cat.set(rec.get("category", "items"))
        self.f_size.set(rec.get("size", ""))
        self.f_art_id.set("" if rec.get("suggested_art_id") is None else str(rec["suggested_art_id"]))
        self.f_path.set(rec.get("target_path", ""))
        self.f_status.set(rec.get("status", "pending"))
        self.prompt_text.delete("1.0", "end")
        self.prompt_text.insert("1.0", rec.get("prompt", ""))

    def clear_form(self) -> None:
        self.selected_req_id = None
        self.f_title.set("")
        self.f_art_id.set("")
        self.f_path.set("")
        self.f_status.set("pending")
        self.prompt_text.delete("1.0", "end")

    def add_new(self) -> None:
        try:
            sid = int(self.f_art_id.get().strip()) if self.f_art_id.get().strip() else None
            rec = self.core.add_art_request(
                title=self.f_title.get(),
                prompt=self.prompt_text.get("1.0", "end").strip(),
                category=self.f_cat.get(),
                size=self.f_size.get().strip() or None,
                suggested_art_id=sid,
                target_path=self.f_path.get().strip(),
            )
            self.refresh_requests()
            self.clear_form()
            self.app.set_status(f"아트 요구사항 등록 완료: {rec['request_id']} ({rec['title']})")
        except Exception as e:
            messagebox.showerror("등록 오류", str(e))

    def save_edit(self) -> None:
        if not self.selected_req_id:
            messagebox.showwarning("선택 필요", "수정할 요구사항 항목을 왼쪽 목록에서 선택하세요.")
            return
        try:
            sid = int(self.f_art_id.get().strip()) if self.f_art_id.get().strip() else None
            self.core.update_art_request(self.selected_req_id, {
                "title": self.f_title.get().strip(),
                "category": self.f_cat.get(),
                "size": self.f_size.get().strip(),
                "suggested_art_id": sid,
                "target_path": self.f_path.get().strip(),
                "status": self.f_status.get(),
                "prompt": self.prompt_text.get("1.0", "end").strip(),
            })
            self.refresh_requests()
            self.app.set_status(f"요구사항 수정 완료: {self.selected_req_id}")
        except Exception as e:
            messagebox.showerror("수정 오류", str(e))

    def delete_selected(self) -> None:
        if not self.selected_req_id:
            return
        if not messagebox.askyesno("삭제 확인", f"{self.selected_req_id} 요구사항을 삭제할까요?"):
            return
        self.core.delete_art_request(self.selected_req_id)
        self.clear_form()
        self.refresh_requests()

    def show_pending_json(self) -> None:
        pending = self.core.list_art_requests("pending")
        win = tk.Toplevel(self)
        win.title(f"LLM 이미지 생성용 대기 큐 (pending: {len(pending)}건)")
        win.geometry("680x460")
        txt = tk.Text(win, bg=BG_INPUT, fg=FG_TEXT, font=("Consolas", 10))
        txt.pack(fill="both", expand=True)
        txt.insert("1.0", json.dumps(pending, ensure_ascii=False, indent=2))
        txt.configure(state="disabled")


# ======================================================================
# TAB 4: DESIGN DOCUMENT EDITOR (기획 문서 JSON 편집기 + 검색)
# ======================================================================
class DesignDocTab(ttk.Frame):
    def __init__(self, parent, app: DesignerApp):
        super().__init__(parent)
        self.app = app
        self.core = app.core

        self.doc_var = tk.StringVar(value="items")
        self.search_var = tk.StringVar()
        self.global_search_var = tk.BooleanVar(value=False)

        self.current_entries: List[Tuple[str, str, str, Any]] = []  # (doc_key, rec_id, label, record)
        self.selected_doc_key: str = "items"
        self.selected_rec_id: Optional[str] = None
        self.field_widgets: Dict[str, Tuple[str, Any, Any]] = {}  # field -> (kind, widget/var, original_value)

        self._build_ui()
        self.refresh_records()

    def _build_ui(self) -> None:
        top = ttk.Frame(self, padding=(8, 6))
        top.pack(fill="x")

        ttk.Label(top, text="기획 문서(JSON):").pack(side="left", padx=(0, 4))
        doc_keys = list(DESIGN_DOCS.keys())
        self.doc_combo = ttk.Combobox(top, state="readonly", width=18, values=doc_keys, textvariable=self.doc_var)
        self.doc_combo.pack(side="left", padx=(0, 10))
        self.doc_combo.bind("<<ComboboxSelected>>", lambda _e: self.refresh_records())

        ttk.Label(top, text="검색:").pack(side="left", padx=(4, 4))
        search_entry = ttk.Entry(top, textvariable=self.search_var, width=28)
        search_entry.pack(side="left", padx=(0, 6))
        self.search_var.trace_add("write", lambda *_: self.refresh_records())

        ttk.Checkbutton(top, text="전체 JSON 통합 검색", variable=self.global_search_var, command=self.refresh_records).pack(side="left", padx=6)
        ttk.Button(top, text="검색 초기화", command=lambda: self.search_var.set("")).pack(side="left", padx=4)

        ttk.Button(top, text="전체 데이터 무결성 검증", command=self.validate_all).pack(side="right", padx=4)

        paned = ttk.PanedWindow(self, orient="horizontal")
        paned.pack(fill="both", expand=True, padx=8, pady=(0, 8))

        # Left: Filtered Record List
        left = ttk.Frame(paned, width=360)
        paned.add(left, weight=1)

        btn_row = ttk.Frame(left)
        btn_row.pack(fill="x", pady=(0, 6))
        ttk.Button(btn_row, text="+ 신규 추가", command=self.add_new_record).pack(side="left", padx=2)
        ttk.Button(btn_row, text="복제", command=self.duplicate_selected).pack(side="left", padx=2)
        ttk.Button(btn_row, text="삭제", command=self.delete_selected).pack(side="right", padx=2)

        self.record_list = tk.Listbox(
            left, bg=BG_INPUT, fg=FG_TEXT, selectbackground="#455a8c", selectforeground="#ffffff",
            font=("Malgun Gothic", 10), activestyle="none"
        )
        sb = ttk.Scrollbar(left, orient="vertical", command=self.record_list.yview)
        self.record_list.configure(yscrollcommand=sb.set)
        self.record_list.pack(side="left", fill="both", expand=True)
        sb.pack(side="right", fill="y")
        self.record_list.bind("<<ListboxSelect>>", self._on_select_record)

        # Right: Dynamic JSON Form Editor
        right = ttk.Frame(paned)
        paned.add(right, weight=2)

        hdr = ttk.Frame(right, padding=(6, 4))
        hdr.pack(fill="x")
        self.form_header = ttk.Label(hdr, text="왼쪽에서 편집할 항목을 선택하세요.", style="Header.TLabel")
        self.form_header.pack(side="left")
        ttk.Button(hdr, text="변경사항 저장 (JSON)", style="Accent.TButton", command=self.save_form).pack(side="right")

        form_canvas = tk.Canvas(right, bg=BG_PANEL, highlightthickness=0)
        f_scroll = ttk.Scrollbar(right, orient="vertical", command=form_canvas.yview)
        self.form_inner = ttk.Frame(form_canvas, padding=10)
        self.form_inner.bind("<Configure>", lambda _e: form_canvas.configure(scrollregion=form_canvas.bbox("all")))
        form_canvas.create_window((0, 0), window=self.form_inner, anchor="nw")
        form_canvas.configure(yscrollcommand=f_scroll.set)
        form_canvas.pack(side="left", fill="both", expand=True)
        f_scroll.pack(side="right", fill="y")

    def refresh_records(self) -> None:
        self.record_list.delete(0, "end")
        self.current_entries.clear()
        q = self.search_var.get().strip()
        target_doc = None if self.global_search_var.get() else self.doc_var.get()
        hits = self.core.search_design_docs(q, doc_key=target_doc)

        for h in hits:
            prefix = f"[{h['doc']}] " if self.global_search_var.get() else ""
            disp = f"{prefix}{h['label']}"
            self.current_entries.append((h["doc"], h["record_id"], disp, h["record"]))
            self.record_list.insert("end", disp)

        self.app.set_status(f"기획 문서 검색 결과: {len(hits)}건 (문서: {target_doc or '전체'})")
        if self.current_entries:
            self.record_list.selection_set(0)
            self._load_entry_into_form(0)

    def _on_select_record(self, _e=None) -> None:
        sel = self.record_list.curselection()
        if not sel:
            return
        self._load_entry_into_form(sel[0])

    def _load_entry_into_form(self, idx: int) -> None:
        if idx < 0 or idx >= len(self.current_entries):
            return
        doc_key, rec_id, _disp, rec = self.current_entries[idx]
        self.selected_doc_key = doc_key
        self.selected_rec_id = rec_id
        self.form_header.configure(text=f"편집 중: {DESIGN_DOCS[doc_key]['file']}  →  {rec_id}")

        for child in self.form_inner.winfo_children():
            child.destroy()
        self.field_widgets.clear()

        if not isinstance(rec, dict):
            return

        self.form_inner.columnconfigure(1, weight=1)
        for row_i, (k, v) in enumerate(rec.items()):
            ttk.Label(self.form_inner, text=f"{k}:", width=22, anchor="e").grid(row=row_i, column=0, sticky="ne", padx=(4, 10), pady=5)
            if isinstance(v, bool):
                var = tk.BooleanVar(value=v)
                chk = ttk.Checkbutton(self.form_inner, variable=var)
                chk.grid(row=row_i, column=1, sticky="w", pady=5)
                self.field_widgets[k] = ("bool", var, v)
            elif isinstance(v, (dict, list)) or (isinstance(v, str) and ("\n" in v or len(v) > 55)):
                h = 5 if isinstance(v, (dict, list)) else 3
                txt = tk.Text(self.form_inner, height=h, width=62, bg=BG_INPUT, fg=FG_TEXT, insertbackground=FG_TEXT, font=("Consolas" if isinstance(v, (dict, list)) else "Malgun Gothic", 10))
                txt.grid(row=row_i, column=1, sticky="ew", pady=4)
                content = json.dumps(v, ensure_ascii=False, indent=2) if isinstance(v, (dict, list)) else v
                txt.insert("1.0", content)
                kind = "json" if isinstance(v, (dict, list)) else "text"
                self.field_widgets[k] = (kind, txt, v)
            else:
                var = tk.StringVar(value="" if v is None else str(v))
                ent = ttk.Entry(self.form_inner, textvariable=var, width=54)
                ent.grid(row=row_i, column=1, sticky="ew", pady=4)
                self.field_widgets[k] = ("scalar", var, v)

    def save_form(self) -> None:
        if not self.selected_rec_id:
            return
        updates: Dict[str, Any] = {}
        try:
            for k, (kind, widget, orig) in self.field_widgets.items():
                if kind == "bool":
                    updates[k] = bool(widget.get())
                elif kind == "json":
                    raw_s = widget.get("1.0", "end").strip()
                    updates[k] = json.loads(raw_s)
                elif kind == "text":
                    updates[k] = widget.get("1.0", "end").rstrip("\n")
                else:
                    s = widget.get()
                    if orig is None and (s == "" or s.lower() == "null"):
                        updates[k] = None
                    elif orig is None:
                        updates[k] = json.loads(s)
                    elif isinstance(orig, int) and not isinstance(orig, bool):
                        updates[k] = int(s)
                    elif isinstance(orig, float):
                        updates[k] = float(s)
                    else:
                        updates[k] = s

            res = self.core.update_doc_record(self.selected_doc_key, self.selected_rec_id, updates, coerce=False)
            self.app.set_status(f"JSON 저장 완료: {self.selected_doc_key} / {res['record_id']}")
            self.refresh_records()
            messagebox.showinfo("저장 완료", f"{DESIGN_DOCS[self.selected_doc_key]['file']} 저장이 완료되었습니다.")
        except Exception as e:
            messagebox.showerror("저장 오류", f"필드 형식을 확인하세요:\n{e}")

    def add_new_record(self) -> None:
        dk = self.doc_var.get()
        if DESIGN_DOCS[dk]["mode"] == "object":
            messagebox.showinfo("안내", "player.json은 단일 스펙 문서입니다. 오른쪽 폼에서 직접 편집 후 저장하세요.")
            return
        try:
            tpl = self.core.make_record_template(dk)
            res = self.core.add_doc_record(dk, tpl)
            self.refresh_records()
            self.app.set_status(f"신규 항목 추가됨: {dk} / {res['record_id']}")
        except Exception as e:
            messagebox.showerror("추가 오류", str(e))

    def duplicate_selected(self) -> None:
        if not self.selected_rec_id or DESIGN_DOCS[self.selected_doc_key]["mode"] == "object":
            return
        try:
            orig = copy.deepcopy(self.core.get_doc_record(self.selected_doc_key, self.selected_rec_id))
            if self.selected_doc_key == "strings":
                orig["key"] = f"{orig['key']}_copy"
            elif "id" in orig:
                if isinstance(orig["id"], int):
                    used = [int(r[2]["id"]) for r in self.core.get_doc_records(self.selected_doc_key)]
                    orig["id"] = max(used) + 1
                else:
                    orig["id"] = f"{orig['id']}_copy"
            res = self.core.add_doc_record(self.selected_doc_key, orig)
            self.refresh_records()
            self.app.set_status(f"복제 완료: {self.selected_doc_key} / {res['record_id']}")
        except Exception as e:
            messagebox.showerror("복제 오류", str(e))

    def delete_selected(self) -> None:
        if not self.selected_rec_id or DESIGN_DOCS[self.selected_doc_key]["mode"] == "object":
            return
        if not messagebox.askyesno("삭제 확인", f"[{self.selected_doc_key}] '{self.selected_rec_id}' 항목을 삭제할까요?"):
            return
        try:
            self.core.delete_doc_record(self.selected_doc_key, self.selected_rec_id)
            self.selected_rec_id = None
            self.refresh_records()
            self.app.set_status("항목이 삭제되었습니다.")
        except Exception as e:
            messagebox.showerror("삭제 오류", str(e))

    def validate_all(self) -> None:
        res = self.core.validate_all_docs()
        if res["ok"]:
            messagebox.showinfo("전체 무결성 검증", "모든 기획 JSON, 타일맵, 아트 매핑, UI 레이아웃 교차 참조 검증 통과!")
        else:
            messagebox.showwarning("검증 이슈 발견", "\n".join(res["issues"]))


# ======================================================================
# SHARED RGBA / CANVAS HELPERS FOR TABS 5 & 6
# ======================================================================
def rgba_to_hex(rgba: Optional[List[int]], fallback: str = "#222638") -> str:
    if not rgba or len(rgba) < 3:
        return fallback
    return f"#{int(rgba[0]):02x}{int(rgba[1]):02x}{int(rgba[2]):02x}"


def rgba_to_str(rgba: Optional[List[int]]) -> str:
    if not rgba:
        return "255,255,255,255"
    return ",".join(str(int(c)) for c in rgba)


# ======================================================================
# TAB 5: LOBBY SCREEN EDITOR (로비 화면 편집 — WYSIWYG 드래그/리사이즈)
# ======================================================================
class LobbyEditorTab(ttk.Frame):
    SCALE = 0.62  # 1280x720 -> 794x446

    def __init__(self, parent, app: DesignerApp):
        super().__init__(parent)
        self.app = app
        self.core = app.core

        self.layout_data: Dict[str, Any] = {}
        self.strings_map: Dict[str, str] = {}
        self.art_lookup: Dict[int, str] = {}
        self.selected_id: Optional[str] = None
        self.snap_grid = tk.BooleanVar(value=True)

        self._drag_mode: Optional[str] = None  # "move" | "resize"
        self._drag_start_mouse: Tuple[int, int] = (0, 0)
        self._drag_start_rect: Tuple[int, int, int, int] = (0, 0, 0, 0)

        self.v_bg_top = tk.StringVar()
        self.v_bg_bot = tk.StringVar()
        self.v_label = tk.StringVar()
        self.v_visible = tk.BooleanVar(value=True)
        self.v_x = tk.StringVar()
        self.v_y = tk.StringVar()
        self.v_w = tk.StringVar()
        self.v_h = tk.StringVar()
        self.v_font = tk.StringVar()
        self.v_art_id = tk.StringVar()
        self.v_text_key = tk.StringVar()
        self.v_text = tk.StringVar()
        self.v_align = tk.StringVar(value="center")
        self.v_color = tk.StringVar()
        self.v_bg_color = tk.StringVar()
        self.v_border_color = tk.StringVar()

        self._build_ui()
        self.reload_layout()

    def _build_ui(self) -> None:
        bar = ttk.Frame(self, padding=(8, 6))
        bar.pack(fill="x")
        ttk.Label(bar, text="로비(타이틀) 화면 WYSIWYG 편집기 (1280×720 기준)", style="Header.TLabel").pack(side="left")
        ttk.Checkbutton(bar, text="8px 격자 스냅", variable=self.snap_grid).pack(side="left", padx=12)
        ttk.Button(bar, text="+ 텍스트 추가", command=lambda: self.add_element("text")).pack(side="left", padx=3)
        ttk.Button(bar, text="+ 스프라이트 추가", command=lambda: self.add_element("sprite")).pack(side="left", padx=3)
        ttk.Button(bar, text="+ 패널 추가", command=lambda: self.add_element("panel")).pack(side="left", padx=3)
        ttk.Button(bar, text="기본값 복원", command=self.reset_layout).pack(side="right", padx=4)
        ttk.Button(bar, text="로비 레이아웃 저장", style="Accent.TButton", command=self.save_layout).pack(side="right", padx=6)

        paned = ttk.PanedWindow(self, orient="horizontal")
        paned.pack(fill="both", expand=True, padx=8, pady=(0, 8))

        # Left: WYSIWYG Canvas + Element list
        left = ttk.Frame(paned)
        paned.add(left, weight=3)

        cw, ch = int(1280 * self.SCALE), int(720 * self.SCALE)
        self.canvas = tk.Canvas(left, width=cw, height=ch, bg="#121622", highlightthickness=1, highlightbackground=ACCENT)
        self.canvas.pack(padx=6, pady=6)
        self.canvas.bind("<Button-1>", self._on_mouse_down)
        self.canvas.bind("<B1-Motion>", self._on_mouse_drag)
        self.canvas.bind("<ButtonRelease-1>", self._on_mouse_up)

        ttk.Label(left, text="※ 캔버스에서 요소를 클릭·드래그해 이동하고, 우하단 노란 핸들을 드래그해 크기를 조절하세요.", style="Muted.TLabel").pack(anchor="w", padx=8)

        self.elem_list = tk.Listbox(left, height=6, bg=BG_INPUT, fg=FG_TEXT, selectbackground="#455a8c", font=("Malgun Gothic", 9))
        self.elem_list.pack(fill="x", padx=6, pady=(6, 2))
        self.elem_list.bind("<<ListboxSelect>>", self._on_list_select)

        # Right: Inspector
        right = ttk.Frame(paned, padding=10)
        paned.add(right, weight=2)

        ttk.Label(right, text="배경 그라데이션 색상", style="Header.TLabel").pack(anchor="w", pady=(0, 4))
        bg_row = ttk.Frame(right)
        bg_row.pack(fill="x", pady=(0, 10))
        ttk.Label(bg_row, text="상단:").pack(side="left")
        ttk.Entry(bg_row, textvariable=self.v_bg_top, width=14).pack(side="left", padx=3)
        ttk.Button(bg_row, text="색상", command=lambda: self._pick_color(self.v_bg_top, True)).pack(side="left", padx=2)
        ttk.Label(bg_row, text="하단:").pack(side="left", padx=(8, 0))
        ttk.Entry(bg_row, textvariable=self.v_bg_bot, width=14).pack(side="left", padx=3)
        ttk.Button(bg_row, text="색상", command=lambda: self._pick_color(self.v_bg_bot, True)).pack(side="left", padx=2)

        ttk.Separator(right, orient="horizontal").pack(fill="x", pady=6)
        self.sel_header = ttk.Label(right, text="선택된 요소 속성", style="Header.TLabel")
        self.sel_header.pack(anchor="w", pady=(0, 6))

        form = ttk.Frame(right)
        form.pack(fill="x")
        form.columnconfigure(1, weight=1)

        rows = [
            ("라벨:", self.v_label),
            ("X / Y:", None),
            ("너비 / 높이:", None),
            ("폰트 크기:", self.v_font),
            ("Art ID (스프라이트):", self.v_art_id),
            ("strings.json 키:", self.v_text_key),
            ("직접 텍스트(우선):", self.v_text),
            ("정렬(left/center/right):", self.v_align),
            ("글자/틴트 RGBA:", self.v_color),
            ("배경 RGBA:", self.v_bg_color),
            ("테두리 RGBA:", self.v_border_color),
        ]
        for i, (lbl, var) in enumerate(rows):
            ttk.Label(form, text=lbl).grid(row=i, column=0, sticky="w", pady=3)
            if lbl == "X / Y:":
                sub = ttk.Frame(form)
                sub.grid(row=i, column=1, sticky="ew", padx=4, pady=3)
                ttk.Entry(sub, textvariable=self.v_x, width=8).pack(side="left")
                ttk.Entry(sub, textvariable=self.v_y, width=8).pack(side="left", padx=6)
                ttk.Checkbutton(sub, text="표시(Visible)", variable=self.v_visible).pack(side="left", padx=6)
            elif lbl == "너비 / 높이:":
                sub = ttk.Frame(form)
                sub.grid(row=i, column=1, sticky="ew", padx=4, pady=3)
                ttk.Entry(sub, textvariable=self.v_w, width=8).pack(side="left")
                ttk.Entry(sub, textvariable=self.v_h, width=8).pack(side="left", padx=6)
            elif "RGBA" in lbl:
                sub = ttk.Frame(form)
                sub.grid(row=i, column=1, sticky="ew", padx=4, pady=3)
                ttk.Entry(sub, textvariable=var).pack(side="left", fill="x", expand=True)
                ttk.Button(sub, text="선택", command=lambda _v=var: self._pick_color(_v, False)).pack(side="right", padx=3)
            else:
                ttk.Entry(form, textvariable=var).grid(row=i, column=1, sticky="ew", padx=4, pady=3)

        btn_f = ttk.Frame(right)
        btn_f.pack(fill="x", pady=10)
        ttk.Button(btn_f, text="속성 적용 (미리보기)", command=self.apply_inspector_to_selected).pack(side="left", padx=3)
        ttk.Button(btn_f, text="선택 요소 삭제", command=self.delete_selected).pack(side="right", padx=3)

    def reload_layout(self) -> None:
        self.layout_data = self.core.load_ui_layout()
        self.strings_map = self.core.get_string_map()
        self.art_lookup = {e["art_id"]: e["path"] for e in self.core.list_art_mappings()}
        lob = self.layout_data.get("lobby", {})
        self.v_bg_top.set(rgba_to_str(lob.get("bg_top_color", [18, 22, 34, 255])))
        self.v_bg_bot.set(rgba_to_str(lob.get("bg_bottom_color", [38, 20, 26, 255])))
        self._refresh_list()
        self.redraw_canvas()

    def _elements(self) -> List[Dict[str, Any]]:
        return self.layout_data.setdefault("lobby", {}).setdefault("elements", [])

    def _get_selected(self) -> Optional[Dict[str, Any]]:
        return next((e for e in self._elements() if e.get("id") == self.selected_id), None)

    def _refresh_list(self) -> None:
        self.elem_list.delete(0, "end")
        elems = self._elements()
        for e in elems:
            vis = "ON" if e.get("visible", True) else "OFF"
            self.elem_list.insert("end", f"[{vis}] {e['id']} ({e.get('type')}) — {e.get('label', '')}  [{e['x']},{e['y']} {e['width']}x{e['height']}]")
        if elems and (self.selected_id is None or not any(e["id"] == self.selected_id for e in elems)):
            self.selected_id = elems[0]["id"]
        self._load_selected_to_inspector()

    def _on_list_select(self, _e=None) -> None:
        sel = self.elem_list.curselection()
        if not sel:
            return
        elems = self._elements()
        if 0 <= sel[0] < len(elems):
            self.selected_id = elems[sel[0]]["id"]
            self._load_selected_to_inspector()
            self.redraw_canvas()

    def _load_selected_to_inspector(self) -> None:
        e = self._get_selected()
        if not e:
            return
        self.sel_header.configure(text=f"선택 요소: {e['id']} ({e.get('type')})")
        self.v_label.set(e.get("label", ""))
        self.v_visible.set(bool(e.get("visible", True)))
        self.v_x.set(str(e.get("x", 0)))
        self.v_y.set(str(e.get("y", 0)))
        self.v_w.set(str(e.get("width", 100)))
        self.v_h.set(str(e.get("height", 40)))
        self.v_font.set(str(e.get("font_size", 18)))
        self.v_art_id.set(str(e.get("art_id", 0)))
        self.v_text_key.set(e.get("text_key", ""))
        self.v_text.set(e.get("text", ""))
        self.v_align.set(e.get("align", "center"))
        self.v_color.set(rgba_to_str(e.get("color", [255, 255, 255, 255])))
        self.v_bg_color.set(rgba_to_str(e.get("bg_color", [15, 18, 28, 210])))
        self.v_border_color.set(rgba_to_str(e.get("border_color", [160, 140, 95, 200])))

    def _pick_color(self, var: tk.StringVar, is_bg: bool) -> None:
        init_hex = "#ffffff"
        try:
            rgba = DesignerCore.parse_rgba(var.get())
            init_hex = rgba_to_hex(rgba)
            alpha = rgba[3]
        except Exception:
            alpha = 255
        chosen = colorchooser.askcolor(color=init_hex, parent=self)
        if chosen and chosen[0]:
            r, g, b = [int(round(c)) for c in chosen[0]]
            var.set(f"{r},{g},{b},{alpha}")
            if is_bg:
                self._apply_bg_vars()
                self.redraw_canvas()
            else:
                self.apply_inspector_to_selected()

    def _apply_bg_vars(self) -> None:
        lob = self.layout_data.setdefault("lobby", {})
        try:
            lob["bg_top_color"] = DesignerCore.parse_rgba(self.v_bg_top.get())
            lob["bg_bottom_color"] = DesignerCore.parse_rgba(self.v_bg_bot.get())
        except Exception:
            pass

    def apply_inspector_to_selected(self) -> None:
        self._apply_bg_vars()
        e = self._get_selected()
        if not e:
            return
        try:
            e["label"] = self.v_label.get().strip()
            e["visible"] = bool(self.v_visible.get())
            e["x"] = int(float(self.v_x.get()))
            e["y"] = int(float(self.v_y.get()))
            e["width"] = max(16, int(float(self.v_w.get())))
            e["height"] = max(16, int(float(self.v_h.get())))
            if self.v_font.get().strip():
                e["font_size"] = int(float(self.v_font.get()))
            if self.v_art_id.get().strip():
                e["art_id"] = int(self.v_art_id.get())
            e["text_key"] = self.v_text_key.get().strip()
            e["text"] = self.v_text.get()
            e["align"] = self.v_align.get().strip() or "center"
            e["color"] = DesignerCore.parse_rgba(self.v_color.get())
            e["bg_color"] = DesignerCore.parse_rgba(self.v_bg_color.get())
            e["border_color"] = DesignerCore.parse_rgba(self.v_border_color.get())
            self._refresh_list()
            self.redraw_canvas()
        except Exception as ex:
            messagebox.showerror("속성 오류", str(ex))

    def _resolve_text(self, e: Dict[str, Any]) -> str:
        if e.get("text"):
            return str(e["text"])
        tk_key = e.get("text_key", "")
        return self.strings_map.get(tk_key, tk_key)

    def redraw_canvas(self) -> None:
        self.canvas.delete("all")
        s = self.SCALE
        cw, ch = int(1280 * s), int(720 * s)
        lob = self.layout_data.get("lobby", {})
        c_top = lob.get("bg_top_color", [18, 22, 34, 255])
        c_bot = lob.get("bg_bottom_color", [38, 20, 26, 255])

        # Draw vertical gradient bands
        bands = 24
        for i in range(bands):
            t = i / max(1, bands - 1)
            r = int(c_top[0] + (c_bot[0] - c_top[0]) * t)
            g = int(c_top[1] + (c_bot[1] - c_top[1]) * t)
            b = int(c_top[2] + (c_bot[2] - c_top[2]) * t)
            y0 = int(ch * i / bands)
            y1 = int(ch * (i + 1) / bands) + 1
            self.canvas.create_rectangle(0, y0, cw, y1, fill=f"#{r:02x}{g:02x}{b:02x}", outline="")

        for e in self._elements():
            if not e.get("visible", True):
                continue
            x0, y0 = e["x"] * s, e["y"] * s
            x1, y1 = (e["x"] + e["width"]) * s, (e["y"] + e["height"]) * s
            etype = e.get("type", "text")

            if etype == "sprite":
                art_path = self.art_lookup.get(int(e.get("art_id", 0)), "")
                fw, fh = int(e.get("frame_w", 0)), int(e.get("frame_h", 0))
                crop = (fw, fh) if fw > 0 and fh > 0 else None
                photo = self.app.get_photo(art_path, max(12, int(x1 - x0)), max(12, int(y1 - y0)), crop_size=crop) if art_path else None
                if photo:
                    self.canvas.create_image(x0, y0, anchor="nw", image=photo)
                else:
                    self.canvas.create_rectangle(x0, y0, x1, y1, fill="#332244", outline="#aa66cc")
            elif etype == "panel":
                self.canvas.create_rectangle(x0, y0, x1, y1, fill=rgba_to_hex(e.get("bg_color")), outline=rgba_to_hex(e.get("border_color"), ACCENT), width=2)
            elif etype == "guide_card":
                self.canvas.create_rectangle(x0, y0, x1, y1, fill=rgba_to_hex(e.get("bg_color")), outline=rgba_to_hex(e.get("border_color"), ACCENT), width=2)
                lines = [self.strings_map.get(k, k) for k in e.get("text_keys", [])]
                preview_txt = "\n".join(lines)
                fs = max(7, int(e.get("font_size", 16) * s * 0.85))
                self.canvas.create_text(x0 + 12, y0 + 10, anchor="nw", text=preview_txt, fill=rgba_to_hex(e.get("color"), "#eeeeee"), font=("Malgun Gothic", fs))
            elif etype == "button":
                self.canvas.create_rectangle(x0, y0, x1, y1, fill=rgba_to_hex(e.get("bg_color"), "#8c302a"), outline=rgba_to_hex(e.get("border_color"), ACCENT), width=2)
                fs = max(8, int(e.get("font_size", 16) * s))
                self.canvas.create_text((x0 + x1) / 2, (y0 + y1) / 2, text=self._resolve_text(e), fill=rgba_to_hex(e.get("color"), "#ffffff"), font=("Malgun Gothic", fs, "bold"))
            elif etype == "name_input":
                self.canvas.create_rectangle(x0, y0, x1, y1, fill="#111521", outline=rgba_to_hex(e.get("border_color"), ACCENT), width=2)
                fs = max(8, int(e.get("font_size", 16) * s * 0.85))
                self.canvas.create_text(x0 + 8, (y0 + y1) / 2, anchor="w", text=self._resolve_text(e) + "  [ 이름 입력 ]", fill="#ffd700", font=("Malgun Gothic", fs))
            elif etype == "text":
                fs = max(8, int(e.get("font_size", 20) * s * 0.85))
                align = e.get("align", "center")
                tx = (x0 + x1) / 2 if align == "center" else (x1 if align == "right" else x0)
                anc = "n" if align == "center" else ("ne" if align == "right" else "nw")
                self.canvas.create_text(tx, y0, anchor=anc, text=self._resolve_text(e), fill=rgba_to_hex(e.get("color"), "#ffd700"), font=("Malgun Gothic", fs, "bold"))

            # Selection box + resize handle
            if e.get("id") == self.selected_id:
                self.canvas.create_rectangle(x0, y0, x1, y1, outline="#00e5ff", width=2, dash=(4, 2))
                self.canvas.create_rectangle(x1 - 8, y1 - 8, x1 + 2, y1 + 2, fill="#ffd700", outline="#111111")

    def _on_mouse_down(self, event) -> None:
        s = self.SCALE
        # Check selected resize handle first
        cur = self._get_selected()
        if cur and cur.get("visible", True):
            rx, ry = (cur["x"] + cur["width"]) * s, (cur["y"] + cur["height"]) * s
            if abs(event.x - rx) <= 10 and abs(event.y - ry) <= 10:
                self._drag_mode = "resize"
                self._drag_start_mouse = (event.x, event.y)
                self._drag_start_rect = (cur["x"], cur["y"], cur["width"], cur["height"])
                return

        # Pick topmost element under cursor
        for e in reversed(self._elements()):
            if not e.get("visible", True):
                continue
            x0, y0 = e["x"] * s, e["y"] * s
            x1, y1 = (e["x"] + e["width"]) * s, (e["y"] + e["height"]) * s
            if x0 <= event.x <= x1 and y0 <= event.y <= y1:
                self.selected_id = e["id"]
                self._drag_mode = "move"
                self._drag_start_mouse = (event.x, event.y)
                self._drag_start_rect = (e["x"], e["y"], e["width"], e["height"])
                self._load_selected_to_inspector()
                self.redraw_canvas()
                return

    def _on_mouse_drag(self, event) -> None:
        if not self._drag_mode:
            return
        e = self._get_selected()
        if not e:
            return
        dx = int(round((event.x - self._drag_start_mouse[0]) / self.SCALE))
        dy = int(round((event.y - self._drag_start_mouse[1]) / self.SCALE))
        ox, oy, ow, oh = self._drag_start_rect
        snap = 8 if self.snap_grid.get() else 1

        if self._drag_mode == "move":
            e["x"] = round((ox + dx) / snap) * snap
            e["y"] = round((oy + dy) / snap) * snap
        elif self._drag_mode == "resize":
            e["width"] = max(24, round((ow + dx) / snap) * snap)
            e["height"] = max(20, round((oh + dy) / snap) * snap)

        self._load_selected_to_inspector()
        self.redraw_canvas()

    def _on_mouse_up(self, _event) -> None:
        if self._drag_mode:
            self._drag_mode = None
            self._refresh_list()

    def add_element(self, elem_type: str) -> None:
        eid = simpledialog.askstring("요소 추가", f"새 {elem_type} 요소 ID (영문/숫자/_):", initialvalue=f"custom_{elem_type}_{len(self._elements())+1}", parent=self)
        if not eid:
            return
        try:
            self.save_layout(silent=True)
            rec = self.core.add_lobby_element({"id": eid.strip(), "type": elem_type, "label": f"커스텀 {elem_type}"})
            self.selected_id = rec["id"]
            self.reload_layout()
            self.app.set_status(f"로비 요소 추가됨: {rec['id']}")
        except Exception as e:
            messagebox.showerror("추가 오류", str(e))

    def delete_selected(self) -> None:
        if not self.selected_id:
            return
        if not messagebox.askyesno("삭제 확인", f"로비 요소 '{self.selected_id}'를 삭제할까요?"):
            return
        self.layout_data["lobby"]["elements"] = [e for e in self._elements() if e["id"] != self.selected_id]
        self.selected_id = None
        self._refresh_list()
        self.redraw_canvas()

    def reset_layout(self) -> None:
        if not messagebox.askyesno("초기화 확인", "로비 화면 레이아웃을 기본값으로 되돌릴까요?"):
            return
        self.core.reset_lobby_layout()
        self.reload_layout()
        self.app.set_status("로비 화면 레이아웃을 기본값으로 복원했습니다.")

    def save_layout(self, silent: bool = False) -> None:
        self._apply_bg_vars()
        self.core.save_ui_layout(self.layout_data)
        self.app.set_status("로비 화면 레이아웃 저장 완료 (data/ui_layout.json)")
        if not silent:
            messagebox.showinfo("저장 완료", "로비 화면 레이아웃이 data/ui_layout.json에 저장되었습니다.")


# ======================================================================
# TAB 6: IN-PLAY UI (HUD) EDITOR (인플레이 UI 화면 편집 — WYSIWYG)
# ======================================================================
class HudEditorTab(ttk.Frame):
    SCALE = 0.62  # 1280x720 -> 794x446

    def __init__(self, parent, app: DesignerApp):
        super().__init__(parent)
        self.app = app
        self.core = app.core

        self.layout_data: Dict[str, Any] = {}
        self.selected_id: Optional[str] = None
        self.snap_grid = tk.BooleanVar(value=True)
        self.show_popups = tk.BooleanVar(value=False)

        self._drag_mode: Optional[str] = None
        self._drag_start_mouse: Tuple[int, int] = (0, 0)
        self._drag_start_rect: Tuple[int, int, int, int] = (0, 0, 0, 0)

        self.v_label = tk.StringVar()
        self.v_visible = tk.BooleanVar(value=True)
        self.v_x = tk.StringVar()
        self.v_y = tk.StringVar()
        self.v_w = tk.StringVar()
        self.v_h = tk.StringVar()
        self.v_cell = tk.StringVar()
        self.v_bg = tk.StringVar()
        self.v_border = tk.StringVar()
        self.v_accent = tk.StringVar()

        self._build_ui()
        self.reload_layout()

    def _build_ui(self) -> None:
        bar = ttk.Frame(self, padding=(8, 6))
        bar.pack(fill="x")
        ttk.Label(bar, text="인플레이 UI (HUD & 팝업창) WYSIWYG 편집기 (1280×720 기준)", style="Header.TLabel").pack(side="left")
        ttk.Checkbutton(bar, text="8px 격자 스냅", variable=self.snap_grid).pack(side="left", padx=10)
        ttk.Checkbutton(bar, text="팝업창(대화/상점/인벤/퀘스트) 함께 표시", variable=self.show_popups, command=self.redraw_canvas).pack(side="left", padx=8)
        ttk.Button(bar, text="기본값 복원", command=self.reset_layout).pack(side="right", padx=4)
        ttk.Button(bar, text="인플레이 UI 저장", style="Accent.TButton", command=self.save_layout).pack(side="right", padx=6)

        paned = ttk.PanedWindow(self, orient="horizontal")
        paned.pack(fill="both", expand=True, padx=8, pady=(0, 8))

        left = ttk.Frame(paned)
        paned.add(left, weight=3)

        cw, ch = int(1280 * self.SCALE), int(720 * self.SCALE)
        self.canvas = tk.Canvas(left, width=cw, height=ch, bg="#1d2c22", highlightthickness=1, highlightbackground=ACCENT_BLUE)
        self.canvas.pack(padx=6, pady=6)
        self.canvas.bind("<Button-1>", self._on_mouse_down)
        self.canvas.bind("<B1-Motion>", self._on_mouse_drag)
        self.canvas.bind("<ButtonRelease-1>", self._on_mouse_up)

        ttk.Label(left, text="※ 상시 HUD 위젯(상태창·미니맵·액션바·보스바 등)과 팝업창의 위치/크기/색상/표시 여부를 자유롭게 배치하세요.", style="Muted.TLabel").pack(anchor="w", padx=8)

        self.widget_list = tk.Listbox(left, height=7, bg=BG_INPUT, fg=FG_TEXT, selectbackground="#455a8c", font=("Malgun Gothic", 9))
        self.widget_list.pack(fill="x", padx=6, pady=(6, 2))
        self.widget_list.bind("<<ListboxSelect>>", self._on_list_select)

        right = ttk.Frame(paned, padding=12)
        paned.add(right, weight=2)

        self.sel_header = ttk.Label(right, text="선택된 UI 위젯 속성", style="Header.TLabel")
        self.sel_header.pack(anchor="w", pady=(0, 8))

        form = ttk.Frame(right)
        form.pack(fill="x")
        form.columnconfigure(1, weight=1)

        specs = [
            ("위젯 이름:", self.v_label),
            ("X / Y:", None),
            ("너비 / 높이:", None),
            ("배경 RGBA:", self.v_bg),
            ("테두리 RGBA:", self.v_border),
            ("강조(Accent) RGBA:", self.v_accent),
            ("미니맵 셀 크기(px):", self.v_cell),
        ]
        for i, (lbl, var) in enumerate(specs):
            ttk.Label(form, text=lbl).grid(row=i, column=0, sticky="w", pady=5)
            if lbl == "X / Y:":
                sub = ttk.Frame(form)
                sub.grid(row=i, column=1, sticky="ew", padx=4, pady=5)
                ttk.Entry(sub, textvariable=self.v_x, width=8).pack(side="left")
                ttk.Entry(sub, textvariable=self.v_y, width=8).pack(side="left", padx=6)
                ttk.Checkbutton(sub, text="표시(Visible)", variable=self.v_visible).pack(side="left", padx=6)
            elif lbl == "너비 / 높이:":
                sub = ttk.Frame(form)
                sub.grid(row=i, column=1, sticky="ew", padx=4, pady=5)
                ttk.Entry(sub, textvariable=self.v_w, width=8).pack(side="left")
                ttk.Entry(sub, textvariable=self.v_h, width=8).pack(side="left", padx=6)
            elif "RGBA" in lbl:
                sub = ttk.Frame(form)
                sub.grid(row=i, column=1, sticky="ew", padx=4, pady=5)
                ttk.Entry(sub, textvariable=var).pack(side="left", fill="x", expand=True)
                ttk.Button(sub, text="선택", command=lambda _v=var: self._pick_color(_v)).pack(side="right", padx=3)
            else:
                ttk.Entry(form, textvariable=var).grid(row=i, column=1, sticky="ew", padx=4, pady=5)

        ttk.Button(right, text="속성 적용 (미리보기)", command=self.apply_inspector).pack(fill="x", pady=12)

    def _widgets(self) -> List[Dict[str, Any]]:
        return self.layout_data.setdefault("hud", {}).setdefault("widgets", [])

    def _get_selected(self) -> Optional[Dict[str, Any]]:
        return next((w for w in self._widgets() if w.get("id") == self.selected_id), None)

    def reload_layout(self) -> None:
        self.layout_data = self.core.load_ui_layout()
        self._refresh_list()
        self.redraw_canvas()

    def _refresh_list(self) -> None:
        self.widget_list.delete(0, "end")
        ws = self._widgets()
        for w in ws:
            vis = "ON" if w.get("visible", True) else "OFF"
            grp = "HUD" if w.get("group") == "hud" else "POPUP"
            self.widget_list.insert("end", f"[{vis}][{grp}] {w['id']} — {w.get('label', '')}  [{w['x']},{w['y']} {w['width']}x{w['height']}]")
        if ws and (self.selected_id is None or not any(w["id"] == self.selected_id for w in ws)):
            self.selected_id = ws[0]["id"]
        self._load_selected()

    def _on_list_select(self, _e=None) -> None:
        sel = self.widget_list.curselection()
        if not sel:
            return
        ws = self._widgets()
        if 0 <= sel[0] < len(ws):
            self.selected_id = ws[sel[0]]["id"]
            if ws[sel[0]].get("group") == "popup":
                self.show_popups.set(True)
            self._load_selected()
            self.redraw_canvas()

    def _load_selected(self) -> None:
        w = self._get_selected()
        if not w:
            return
        self.sel_header.configure(text=f"선택 위젯: {w['id']} ({w.get('group', 'hud')})")
        self.v_label.set(w.get("label", ""))
        self.v_visible.set(bool(w.get("visible", True)))
        self.v_x.set(str(w.get("x", 0)))
        self.v_y.set(str(w.get("y", 0)))
        self.v_w.set(str(w.get("width", 200)))
        self.v_h.set(str(w.get("height", 100)))
        self.v_bg.set(rgba_to_str(w.get("bg_color", [14, 16, 24, 215])))
        self.v_border.set(rgba_to_str(w.get("border_color", [130, 118, 92, 220])))
        self.v_accent.set(rgba_to_str(w.get("accent_color", [255, 203, 0, 255])))
        self.v_cell.set(str(w.get("cell_size", 5)))

    def _pick_color(self, var: tk.StringVar) -> None:
        init_hex, alpha = "#222638", 220
        try:
            rgba = DesignerCore.parse_rgba(var.get())
            init_hex, alpha = rgba_to_hex(rgba), rgba[3]
        except Exception:
            pass
        chosen = colorchooser.askcolor(color=init_hex, parent=self)
        if chosen and chosen[0]:
            r, g, b = [int(round(c)) for c in chosen[0]]
            var.set(f"{r},{g},{b},{alpha}")
            self.apply_inspector()

    def apply_inspector(self) -> None:
        w = self._get_selected()
        if not w:
            return
        try:
            w["label"] = self.v_label.get().strip()
            w["visible"] = bool(self.v_visible.get())
            w["x"] = int(float(self.v_x.get()))
            w["y"] = int(float(self.v_y.get()))
            w["width"] = max(40, int(float(self.v_w.get())))
            w["height"] = max(24, int(float(self.v_h.get())))
            w["bg_color"] = DesignerCore.parse_rgba(self.v_bg.get())
            w["border_color"] = DesignerCore.parse_rgba(self.v_border.get())
            w["accent_color"] = DesignerCore.parse_rgba(self.v_accent.get())
            if w["id"] == "minimap" and self.v_cell.get().strip():
                w["cell_size"] = max(2, int(float(self.v_cell.get())))
            self._refresh_list()
            self.redraw_canvas()
        except Exception as e:
            messagebox.showerror("속성 오류", str(e))

    def _visible_widgets_for_canvas(self) -> List[Dict[str, Any]]:
        out = []
        for w in self._widgets():
            if w.get("group") == "popup" and not self.show_popups.get() and w.get("id") != self.selected_id:
                continue
            out.append(w)
        return out

    def redraw_canvas(self) -> None:
        self.canvas.delete("all")
        s = self.SCALE
        cw, ch = int(1280 * s), int(720 * s)

        # Subtle mock game viewport grid
        step = int(64 * s)
        for gx in range(0, cw, step):
            self.canvas.create_line(gx, 0, gx, ch, fill="#24382b")
        for gy in range(0, ch, step):
            self.canvas.create_line(0, gy, cw, gy, fill="#24382b")
        self.canvas.create_oval(cw / 2 - 12, ch / 2 - 12, cw / 2 + 12, ch / 2 + 12, fill="#4e80d8", outline="#ffffff", width=2)
        self.canvas.create_text(cw / 2, ch / 2 + 22, text="플레이어 시점(중앙)", fill="#a8ccb4", font=("Malgun Gothic", 8))

        for w in self._visible_widgets_for_canvas():
            x0, y0 = w["x"] * s, w["y"] * s
            x1, y1 = (w["x"] + w["width"]) * s, (w["y"] + w["height"]) * s
            vis = w.get("visible", True)
            bg = rgba_to_hex(w.get("bg_color"), "#121520")
            bd = rgba_to_hex(w.get("border_color"), ACCENT)
            ac = rgba_to_hex(w.get("accent_color"), ACCENT)

            self.canvas.create_rectangle(x0, y0, x1, y1, fill=bg if vis else "#222222", outline=bd, width=2, dash=() if vis else (3, 3))
            title = f"{w['id']} ({'' if vis else '숨김 '}{w['width']}x{w['height']})"
            self.canvas.create_text(x0 + 6, y0 + 5, anchor="nw", text=title, fill=ac if vis else "#777777", font=("Malgun Gothic", 8, "bold"))

            # Mini interior mockup cues
            wid = w["id"]
            if wid == "player_status" and vis:
                self.canvas.create_rectangle(x0 + 8, y0 + 22, x1 - 8, y0 + 32, fill="#d73034", outline="")
                self.canvas.create_rectangle(x0 + 8, y0 + 36, x1 - 8, y0 + 44, fill="#4b9bf5", outline="")
            elif wid == "boss_bar" and vis:
                self.canvas.create_rectangle(x0 + 8, y0 + 18, x1 - 8, y1 - 6, fill="#cd232d", outline="")
            elif wid == "action_bar" and vis:
                for k in range(7):
                    sx = x0 + 8 + k * ((x1 - x0 - 16) / 7)
                    self.canvas.create_rectangle(sx, y0 + 6, sx + ((x1 - x0 - 24) / 7) - 3, y1 - 5, fill="#24293b", outline="#666052")

            if w["id"] == self.selected_id:
                self.canvas.create_rectangle(x0, y0, x1, y1, outline="#00e5ff", width=2, dash=(4, 2))
                self.canvas.create_rectangle(x1 - 8, y1 - 8, x1 + 2, y1 + 2, fill="#ffd700", outline="#111111")

    def _on_mouse_down(self, event) -> None:
        s = self.SCALE
        cur = self._get_selected()
        if cur:
            rx, ry = (cur["x"] + cur["width"]) * s, (cur["y"] + cur["height"]) * s
            if abs(event.x - rx) <= 10 and abs(event.y - ry) <= 10:
                self._drag_mode = "resize"
                self._drag_start_mouse = (event.x, event.y)
                self._drag_start_rect = (cur["x"], cur["y"], cur["width"], cur["height"])
                return

        for w in reversed(self._visible_widgets_for_canvas()):
            x0, y0 = w["x"] * s, w["y"] * s
            x1, y1 = (w["x"] + w["width"]) * s, (w["y"] + w["height"]) * s
            if x0 <= event.x <= x1 and y0 <= event.y <= y1:
                self.selected_id = w["id"]
                self._drag_mode = "move"
                self._drag_start_mouse = (event.x, event.y)
                self._drag_start_rect = (w["x"], w["y"], w["width"], w["height"])
                self._load_selected()
                self.redraw_canvas()
                return

    def _on_mouse_drag(self, event) -> None:
        if not self._drag_mode:
            return
        w = self._get_selected()
        if not w:
            return
        dx = int(round((event.x - self._drag_start_mouse[0]) / self.SCALE))
        dy = int(round((event.y - self._drag_start_mouse[1]) / self.SCALE))
        ox, oy, ow, oh = self._drag_start_rect
        snap = 8 if self.snap_grid.get() else 1

        if self._drag_mode == "move":
            w["x"] = round((ox + dx) / snap) * snap
            w["y"] = round((oy + dy) / snap) * snap
        elif self._drag_mode == "resize":
            w["width"] = max(48, round((ow + dx) / snap) * snap)
            w["height"] = max(24, round((oh + dy) / snap) * snap)

        self._load_selected()
        self.redraw_canvas()

    def _on_mouse_up(self, _event) -> None:
        if self._drag_mode:
            self._drag_mode = None
            self._refresh_list()

    def reset_layout(self) -> None:
        if not messagebox.askyesno("초기화 확인", "인플레이 UI 레이아웃을 기본값으로 복원할까요?"):
            return
        self.core.reset_hud_layout()
        self.reload_layout()
        self.app.set_status("인플레이 UI 레이아웃을 기본값으로 복원했습니다.")

    def save_layout(self) -> None:
        self.core.save_ui_layout(self.layout_data)
        self.app.set_status("인플레이 UI 레이아웃 저장 완료 (data/ui_layout.json)")
        messagebox.showinfo("저장 완료", "인플레이 UI 레이아웃이 data/ui_layout.json에 저장되었습니다.")


# ======================================================================
# TAB 7: SKILL PIPELINE COMPOSER (스킬 파이프라인 빌더 — data/skills.json)
# ======================================================================
class SkillPipelineTab(ttk.Frame):
    def __init__(self, parent, app: DesignerApp):
        super().__init__(parent)
        self.app = app
        self.core = app.core

        self.selected_skill_id: Optional[str] = None
        self.selected_node_path: Optional[str] = None
        self.art_lookup: Dict[int, str] = {}
        self._canvas_hitboxes: List[Tuple[float, float, float, float, str]] = []
        self._field_vars: Dict[str, Tuple[str, Any]] = {}

        # Global slot config vars
        self.v_def_slots = tk.StringVar()
        self.v_max_slots = tk.StringVar()
        self.v_expand_cost = tk.StringVar()

        # Skill meta vars
        self.v_sk_id = tk.StringVar()
        self.v_sk_name = tk.StringVar()
        self.v_sk_desc = tk.StringVar()
        self.v_sk_icon = tk.StringVar()
        self.v_sk_cost_type = tk.StringVar(value="mp")
        self.v_sk_cost_amt = tk.StringVar(value="20")
        self.v_sk_cd = tk.StringVar(value="4.0")
        self.v_sk_unlock = tk.StringVar(value="1")
        self.v_multi_cost_type = tk.StringVar(value="cast")
        self.v_multi_cost_amt = tk.StringVar(value="1.5")
        self._editing_costs: List[Dict[str, Any]] = []

        self.v_add_effect_type = tk.StringVar(value="damage_aoe")
        self.v_node_type_edit = tk.StringVar(value="damage_aoe")

        self._build_ui()
        self.reload_all()

    def _build_ui(self) -> None:
        # Top toolbar: Global slot config + Skill CRUD
        top = ttk.Frame(self)
        top.pack(fill="x", padx=8, pady=6)

        ttk.Label(top, text="기본 슬롯:").pack(side="left")
        ttk.Entry(top, textvariable=self.v_def_slots, width=4).pack(side="left", padx=(3, 8))
        ttk.Label(top, text="최대 슬롯(≤10):").pack(side="left")
        ttk.Entry(top, textvariable=self.v_max_slots, width=4).pack(side="left", padx=(3, 8))
        ttk.Label(top, text="슬롯 확장(G):").pack(side="left")
        ttk.Entry(top, textvariable=self.v_expand_cost, width=6).pack(side="left", padx=(3, 6))
        ttk.Button(top, text="슬롯 설정 저장", command=self.save_slot_config).pack(side="left", padx=4)

        ttk.Separator(top, orient="vertical").pack(side="left", fill="y", padx=10)
        ttk.Button(top, text="+ 새 스킬", style="Accent.TButton", command=self.create_skill_dialog).pack(side="left", padx=3)
        ttk.Button(top, text="스킬 복제", command=self.duplicate_selected_skill).pack(side="left", padx=3)
        ttk.Button(top, text="스킬 삭제", command=self.delete_selected_skill).pack(side="left", padx=3)
        ttk.Button(top, text="스킬 검증", command=self.validate_skills_ui).pack(side="right", padx=3)
        ttk.Button(top, text="새로고침", command=self.reload_all).pack(side="right", padx=3)

        body = ttk.Frame(self)
        body.pack(fill="both", expand=True, padx=8, pady=(0, 8))

        # --- LEFT PANE: Skill List + Meta Editor ---
        left = ttk.Frame(body, width=310)
        left.pack(side="left", fill="y", padx=(0, 8))
        left.pack_propagate(False)

        ttk.Label(left, text="스킬 목록 (data/skills.json)", style="Header.TLabel").pack(anchor="w", pady=(0, 4))
        self.skill_list = tk.Listbox(
            left, bg=BG_INPUT, fg=FG_TEXT, selectbackground="#3f537a",
            font=("Malgun Gothic", 9), height=11, exportselection=False
        )
        self.skill_list.pack(fill="x")
        self.skill_list.bind("<<ListboxSelect>>", self._on_skill_select)

        ttk.Separator(left, orient="horizontal").pack(fill="x", pady=8)

        meta_hdr = ttk.Frame(left)
        meta_hdr.pack(fill="x", pady=(0, 4))
        ttk.Label(meta_hdr, text="스킬 기본 정보", style="Header.TLabel").pack(side="left")
        self.icon_preview_lbl = tk.Label(meta_hdr, bg=BG_INPUT, width=36, height=36)
        self.icon_preview_lbl.pack(side="right")

        form = ttk.Frame(left)
        form.pack(fill="x")
        form.columnconfigure(1, weight=1)

        meta_rows = [
            ("스킬 ID:", self.v_sk_id, "readonly"),
            ("스킬명:", self.v_sk_name, "entry"),
            ("설명:", self.v_sk_desc, "entry"),
            ("아이콘 Art ID:", self.v_sk_icon, "entry"),
            ("코스트 종류:", self.v_sk_cost_type, "cost"),
            ("코스트 수치:", self.v_sk_cost_amt, "entry"),
            ("쿨다운 (초):", self.v_sk_cd, "entry"),
            ("해금 레벨:", self.v_sk_unlock, "entry"),
        ]
        for r, (lbl, var, kind) in enumerate(meta_rows):
            ttk.Label(form, text=lbl).grid(row=r, column=0, sticky="w", pady=3)
            if kind == "readonly":
                ttk.Entry(form, textvariable=var, state="readonly").grid(row=r, column=1, sticky="ew", padx=4, pady=3)
            elif kind == "cost":
                ttk.Combobox(form, textvariable=var, values=list(SKILL_COST_TYPES), state="readonly").grid(row=r, column=1, sticky="ew", padx=4, pady=3)
            else:
                ttk.Entry(form, textvariable=var).grid(row=r, column=1, sticky="ew", padx=4, pady=3)

        # Multi-cost simultaneous list editor
        mc_box = ttk.LabelFrame(left, text="복합 코스트 (다중 동시 적용)", padding=6)
        mc_box.pack(fill="x", pady=(6, 0))
        self.multi_cost_list = tk.Listbox(
            mc_box, height=3, bg=BG_INPUT, fg=FG_TEXT, selectbackground=ACCENT,
            selectforeground="#111111", bd=0, highlightthickness=1, highlightbackground=BG_PANEL,
            exportselection=False,
        )
        self.multi_cost_list.pack(fill="x", pady=(0, 4))
        mc_ctrl = ttk.Frame(mc_box)
        mc_ctrl.pack(fill="x")
        ttk.Combobox(
            mc_ctrl, textvariable=self.v_multi_cost_type,
            values=[c for c in SKILL_COST_TYPES if c != "none"], state="readonly", width=7
        ).pack(side="left")
        ttk.Entry(mc_ctrl, textvariable=self.v_multi_cost_amt, width=6).pack(side="left", padx=3)
        ttk.Button(mc_ctrl, text="+ 추가", width=6, command=self._add_multi_cost_entry).pack(side="left", padx=2)
        ttk.Button(mc_ctrl, text="- 삭제", width=6, command=self._remove_multi_cost_entry).pack(side="left")

        ttk.Button(left, text="기본 정보 저장", style="Accent.TButton", command=self.save_skill_meta).pack(fill="x", pady=(8, 0))

        # --- CENTER PANE: Visual Pipeline Flow Canvas + Hierarchical Tree ---
        center = ttk.Frame(body)
        center.pack(side="left", fill="both", expand=True, padx=(0, 8))

        ttk.Label(center, text="시각적 스킬 파이프라인 흐름 (노드 클릭으로 선택)", style="Header.TLabel").pack(anchor="w", pady=(0, 4))
        canvas_wrap = ttk.Frame(center)
        canvas_wrap.pack(fill="both", expand=True)
        self.flow_canvas = tk.Canvas(canvas_wrap, bg="#12141e", height=290, highlightthickness=1, highlightbackground="#3a415a")
        hsb = ttk.Scrollbar(canvas_wrap, orient="horizontal", command=self.flow_canvas.xview)
        vsb = ttk.Scrollbar(canvas_wrap, orient="vertical", command=self.flow_canvas.yview)
        self.flow_canvas.configure(xscrollcommand=hsb.set, yscrollcommand=vsb.set)
        self.flow_canvas.grid(row=0, column=0, sticky="nsew")
        vsb.grid(row=0, column=1, sticky="ns")
        hsb.grid(row=1, column=0, sticky="ew")
        canvas_wrap.rowconfigure(0, weight=1)
        canvas_wrap.columnconfigure(0, weight=1)
        self.flow_canvas.bind("<Button-1>", self._on_canvas_click)

        # Effect Add / Reorder Toolbar
        ctrl = ttk.Frame(center)
        ctrl.pack(fill="x", pady=(8, 4))
        ttk.Label(ctrl, text="공용 효과:").pack(side="left")
        effect_choices = [f"{k} — {v['label'].split(' (')[0]}" for k, v in SKILL_EFFECT_CATALOG.items()]
        self.add_combo = ttk.Combobox(ctrl, textvariable=self.v_add_effect_type, values=effect_choices, state="readonly", width=26)
        self.add_combo.pack(side="left", padx=4)
        self.add_combo.current(0)

        ttk.Button(ctrl, text="+ 루트 추가", style="Accent.TButton", command=self.add_root_effect).pack(side="left", padx=2)
        ttk.Button(ctrl, text="+ 하위(on_hit/explode)", command=self.add_child_effect).pack(side="left", padx=2)
        ttk.Button(ctrl, text="▲", width=3, command=lambda: self.move_selected_effect("up")).pack(side="left", padx=2)
        ttk.Button(ctrl, text="▼", width=3, command=lambda: self.move_selected_effect("down")).pack(side="left", padx=2)
        ttk.Button(ctrl, text="삭제", command=self.remove_selected_effect).pack(side="right", padx=2)

        # Pipeline Treeview
        tree_wrap = ttk.Frame(center)
        tree_wrap.pack(fill="both", expand=True)
        self.pipe_tree = ttk.Treeview(tree_wrap, columns=("type", "summary"), show="tree headings", height=10)
        self.pipe_tree.heading("#0", text="경로 / 단계")
        self.pipe_tree.heading("type", text="공용 효과 메소드")
        self.pipe_tree.heading("summary", text="주요 파라미터")
        self.pipe_tree.column("#0", width=155)
        self.pipe_tree.column("type", width=150)
        self.pipe_tree.column("summary", width=260)
        tsb = ttk.Scrollbar(tree_wrap, orient="vertical", command=self.pipe_tree.yview)
        self.pipe_tree.configure(yscrollcommand=tsb.set)
        self.pipe_tree.pack(side="left", fill="both", expand=True)
        tsb.pack(side="right", fill="y")
        self.pipe_tree.bind("<<TreeviewSelect>>", self._on_tree_select)

        # --- RIGHT PANE: Dynamic Effect Node Inspector + Live JSON Preview ---
        right = ttk.Frame(body, width=340)
        right.pack(side="right", fill="y")
        right.pack_propagate(False)

        self.node_header = ttk.Label(right, text="선택된 효과 노드 속성", style="Header.TLabel")
        self.node_header.pack(anchor="w", pady=(0, 4))
        self.node_desc_lbl = ttk.Label(right, text="왼쪽/중앙에서 효과 노드를 선택하세요.", style="Muted.TLabel", wraplength=325)
        self.node_desc_lbl.pack(anchor="w", pady=(0, 6))

        type_row = ttk.Frame(right)
        type_row.pack(fill="x", pady=(0, 6))
        ttk.Label(type_row, text="효과 타입:").pack(side="left")
        self.node_type_combo = ttk.Combobox(type_row, textvariable=self.v_node_type_edit, values=list(SKILL_EFFECT_CATALOG.keys()), state="readonly", width=22)
        self.node_type_combo.pack(side="left", padx=6, fill="x", expand=True)
        self.node_type_combo.bind("<<ComboboxSelected>>", self._on_node_type_change)

        self.inspector_frame = ttk.Frame(right)
        self.inspector_frame.pack(fill="x", pady=4)

        ttk.Button(right, text="효과 노드 속성 저장", style="Accent.TButton", command=self.save_selected_effect).pack(fill="x", pady=(6, 8))

        ttk.Separator(right, orient="horizontal").pack(fill="x", pady=4)
        ttk.Label(right, text="실시간 스킬 JSON 미리보기", style="Header.TLabel").pack(anchor="w", pady=(2, 4))
        self.json_preview = tk.Text(right, bg="#12141e", fg="#c6d0f5", font=("Consolas", 8), height=14, wrap="none")
        self.json_preview.pack(fill="both", expand=True)

    # ------------------------------------------------------------------
    # Data Reload & Rendering
    # ------------------------------------------------------------------
    def reload_all(self) -> None:
        self.art_lookup = {e["art_id"]: e["path"] for e in self.core.list_art_mappings()}
        cfg = self.core.get_skill_config()
        self.v_def_slots.set(str(cfg["default_equip_slots"]))
        self.v_max_slots.set(str(cfg["max_equip_slots"]))
        self.v_expand_cost.set(str(cfg["slot_expand_gold_cost"]))

        skills = self.core.list_skills()
        self.skill_list.delete(0, "end")
        for s in skills:
            cost_lbl = s.get("cost_summary") or f"{s['cost_type']}:{s['cost_amount']}"
            self.skill_list.insert(
                "end",
                f"{s['name']} [{s['id']}] ({cost_lbl}, 노드 {s['node_count']})"
            )

        ids = [s["id"] for s in skills]
        if ids:
            if self.selected_skill_id not in ids:
                self.selected_skill_id = ids[0]
                self.selected_node_path = None
            idx = ids.index(self.selected_skill_id)
            self.skill_list.selection_clear(0, "end")
            self.skill_list.selection_set(idx)
            self._load_selected_skill()
        else:
            self.selected_skill_id = None
            self.selected_node_path = None
            self.flow_canvas.delete("all")
            self.pipe_tree.delete(*self.pipe_tree.get_children())

    def _on_skill_select(self, _e=None) -> None:
        sel = self.skill_list.curselection()
        if not sel:
            return
        skills = self.core.list_skills()
        if 0 <= sel[0] < len(skills):
            self.selected_skill_id = skills[sel[0]]["id"]
            self.selected_node_path = None
            self._load_selected_skill()

    def _load_selected_skill(self) -> None:
        if not self.selected_skill_id:
            return
        try:
            sk = self.core.get_skill(self.selected_skill_id)
        except Exception:
            return

        self.v_sk_id.set(sk.get("id", ""))
        self.v_sk_name.set(sk.get("name", ""))
        self.v_sk_desc.set(sk.get("description", ""))
        self.v_sk_icon.set(str(sk.get("icon_art_id", 602)))
        self.v_sk_cost_type.set(sk.get("cost_type", "mp"))
        self.v_sk_cost_amt.set(str(sk.get("cost_amount", 0)))
        self.v_sk_cd.set(str(sk.get("cooldown", 3.0)))
        self.v_sk_unlock.set(str(sk.get("unlock_level", 1)))
        self._editing_costs = self.core.get_effective_skill_costs(sk)
        self._refresh_multi_cost_listbox()

        # Icon preview
        art_path = self.art_lookup.get(int(sk.get("icon_art_id", 602)), "")
        photo = self.app.get_photo(art_path, 32, 32, crop_size=(32, 32)) if art_path else None
        if photo:
            self.icon_preview_lbl.configure(image=photo, text="")
            self.icon_preview_lbl._photo_ref = photo
        else:
            self.icon_preview_lbl.configure(image="", text="?")

        # Populate Pipeline Treeview
        self.pipe_tree.delete(*self.pipe_tree.get_children())
        all_paths: List[str] = []

        def _populate(parent_iid: str, effects: List[Dict[str, Any]], prefix: str, branch_tag: str = "") -> None:
            for idx, ef in enumerate(effects):
                path = f"{prefix}{idx}"
                all_paths.append(path)
                et = ef.get("type", "?")
                summary = ", ".join(f"{k}={v}" for k, v in ef.items() if k not in ("type", "on_hit", "on_explode"))
                label = f"{branch_tag}[{path}]" if branch_tag else f"[{path}]"
                self.pipe_tree.insert(parent_iid, "end", iid=path, text=label, values=(et, summary), open=True)
                if isinstance(ef.get("on_hit"), list) and ef["on_hit"]:
                    _populate(path, ef["on_hit"], f"{path}.on_hit.", "↳ 적중(on_hit) ")
                if isinstance(ef.get("on_explode"), list) and ef["on_explode"]:
                    _populate(path, ef["on_explode"], f"{path}.on_explode.", "↳ 폭발(on_explode) ")

        _populate("", sk.get("effects", []), "")

        if all_paths:
            if self.selected_node_path not in all_paths:
                self.selected_node_path = all_paths[0]
            self.pipe_tree.selection_set(self.selected_node_path)
            self._load_node_inspector(sk, self.selected_node_path)
        else:
            self.selected_node_path = None
            self._clear_node_inspector()

        self._draw_flow_canvas(sk)

        self.json_preview.delete("1.0", "end")
        self.json_preview.insert("1.0", json.dumps(sk, ensure_ascii=False, indent=2))

    def _draw_flow_canvas(self, sk: Dict[str, Any]) -> None:
        c = self.flow_canvas
        c.delete("all")
        self._canvas_hitboxes.clear()

        # Draw Cast Trigger Root Box
        rx0, ry0, rx1, ry1 = 16, 20, 172, 74
        c.create_rectangle(rx0, ry0, rx1, ry1, fill="#28324c", outline=ACCENT, width=2)
        c.create_text((rx0 + rx1) / 2, ry0 + 18, text=f"시전: {sk.get('name', '')}", fill=ACCENT, font=("Malgun Gothic", 9, "bold"))
        c.create_text(
            (rx0 + rx1) / 2, ry0 + 38,
            text=f"{self.core.format_skill_costs_summary(sk)} | {sk.get('cooldown',0)}s",
            fill="#d9e4ff", font=("Malgun Gothic", 8)
        )

        box_w, box_h = 185, 52
        col_step = 225
        row_step = 68
        cursor_y = [20]
        max_x = [rx1 + 40]

        def _draw_list(effects: List[Dict[str, Any]], prefix: str, col: int, parent_anchor: Tuple[float, float], edge_label: str) -> None:
            for idx, ef in enumerate(effects):
                path = f"{prefix}{idx}"
                et = ef.get("type", "?")
                cat = SKILL_EFFECT_CATALOG.get(et, {"label": et, "color": "#556078"})
                bx0 = 16 + col * col_step
                by0 = cursor_y[0]
                bx1 = bx0 + box_w
                by1 = by0 + box_h
                max_x[0] = max(max_x[0], bx1 + 30)

                # Edge arrow from parent
                px, py = parent_anchor
                mid_x = (px + bx0) / 2
                c.create_line(px, py, mid_x, py, mid_x, (by0 + by1) / 2, bx0, (by0 + by1) / 2,
                              fill="#8fb4ff" if edge_label else "#7c859e", width=2, arrow="last")
                if edge_label:
                    c.create_text(mid_x, (by0 + by1) / 2 - 10, text=edge_label, fill="#ffd76a", font=("Malgun Gothic", 8, "bold"))

                selected = (path == self.selected_node_path)
                c.create_rectangle(
                    bx0, by0, bx1, by1,
                    fill=cat["color"],
                    outline="#00e5ff" if selected else "#10131d",
                    width=3 if selected else 1,
                )
                short_lbl = cat["label"].split(" (")[0]
                c.create_text(bx0 + 8, by0 + 14, anchor="w", text=f"[{path}] {short_lbl}", fill="#ffffff", font=("Malgun Gothic", 9, "bold"))
                brief = " ".join(f"{k}:{v}" for k, v in ef.items() if k not in ("type", "on_hit", "on_explode", "tint"))[:26]
                c.create_text(bx0 + 8, by0 + 36, anchor="w", text=brief or et, fill="#f3f6ff", font=("Malgun Gothic", 8))
                self._canvas_hitboxes.append((bx0, by0, bx1, by1, path))

                anchor_right = (bx1, (by0 + by1) / 2)
                has_hit = isinstance(ef.get("on_hit"), list) and len(ef["on_hit"]) > 0
                has_exp = isinstance(ef.get("on_explode"), list) and len(ef["on_explode"]) > 0
                if has_hit:
                    _draw_list(ef["on_hit"], f"{path}.on_hit.", col + 1, anchor_right, "on_hit")
                if has_exp:
                    if has_hit:
                        cursor_y[0] += row_step
                    _draw_list(ef["on_explode"], f"{path}.on_explode.", col + 1, anchor_right, "on_explode")
                if not has_hit and not has_exp:
                    cursor_y[0] += row_step

        efs = sk.get("effects", [])
        if efs:
            _draw_list(efs, "", 1, (rx1, (ry0 + ry1) / 2), "")
        else:
            c.create_text(rx1 + 120, (ry0 + ry1) / 2, text="효과 노드가 없습니다. 아래에서 '+ 루트 추가'를 누르세요.", fill=FG_MUTED, font=("Malgun Gothic", 9))

        c.configure(scrollregion=(0, 0, max(620, max_x[0]), max(260, cursor_y[0] + 30)))

    def _on_canvas_click(self, event) -> None:
        cx = self.flow_canvas.canvasx(event.x)
        cy = self.flow_canvas.canvasy(event.y)
        for x0, y0, x1, y1, path in self._canvas_hitboxes:
            if x0 <= cx <= x1 and y0 <= cy <= y1:
                self.selected_node_path = path
                if self.pipe_tree.exists(path):
                    self.pipe_tree.selection_set(path)
                sk = self.core.get_skill(self.selected_skill_id)
                self._load_node_inspector(sk, path)
                self._draw_flow_canvas(sk)
                return

    def _on_tree_select(self, _e=None) -> None:
        sel = self.pipe_tree.selection()
        if not sel or not self.selected_skill_id:
            return
        self.selected_node_path = sel[0]
        sk = self.core.get_skill(self.selected_skill_id)
        self._load_node_inspector(sk, self.selected_node_path)
        self._draw_flow_canvas(sk)

    def _clear_node_inspector(self) -> None:
        for w in self.inspector_frame.winfo_children():
            w.destroy()
        self._field_vars.clear()
        self.node_header.configure(text="선택된 효과 노드 없음")
        self.node_desc_lbl.configure(text="파이프라인에 효과 노드를 추가하거나 선택하세요.")

    def _load_node_inspector(self, sk: Dict[str, Any], node_path: str) -> None:
        for w in self.inspector_frame.winfo_children():
            w.destroy()
        self._field_vars.clear()
        try:
            plist, idx = DesignerCore._resolve_effect_list_and_index(sk, node_path)
            node = plist[idx]
        except Exception:
            self._clear_node_inspector()
            return

        et = node.get("type", "damage_aoe")
        spec = SKILL_EFFECT_CATALOG.get(et, {})
        self.node_header.configure(text=f"효과 노드 [{node_path}] — {et}")
        self.node_desc_lbl.configure(text=spec.get("description", ""))
        self.v_node_type_edit.set(et)

        self.inspector_frame.columnconfigure(1, weight=1)
        fields = spec.get("fields", [])
        defaults = spec.get("defaults", {})

        for r, (fname, flabel, fkind) in enumerate(fields):
            ttk.Label(self.inspector_frame, text=flabel + ":").grid(row=r, column=0, sticky="w", pady=3)
            cur_val = node.get(fname, defaults.get(fname, ""))
            if fkind == "bool":
                var = tk.BooleanVar(value=bool(cur_val))
                ttk.Checkbutton(self.inspector_frame, variable=var).grid(row=r, column=1, sticky="w", padx=4, pady=3)
                self._field_vars[fname] = (fkind, var)
            elif fkind == "target":
                var = tk.StringVar(value=str(cur_val or "self"))
                ttk.Combobox(self.inspector_frame, textvariable=var, values=list(SKILL_TARGETS), state="readonly").grid(row=r, column=1, sticky="ew", padx=4, pady=3)
                self._field_vars[fname] = (fkind, var)
            elif fkind == "resource":
                var = tk.StringVar(value=str(cur_val or "mp"))
                ttk.Combobox(self.inspector_frame, textvariable=var, values=["mp", "energy", "hp"], state="readonly").grid(row=r, column=1, sticky="ew", padx=4, pady=3)
                self._field_vars[fname] = (fkind, var)
            elif fkind == "rgba":
                var = tk.StringVar(value=rgba_to_str(cur_val if isinstance(cur_val, list) else [255, 255, 255, 255]))
                sub = ttk.Frame(self.inspector_frame)
                sub.grid(row=r, column=1, sticky="ew", padx=4, pady=3)
                ttk.Entry(sub, textvariable=var).pack(side="left", fill="x", expand=True)
                ttk.Button(sub, text="색상", width=5, command=lambda _v=var: self._pick_rgba(_v)).pack(side="right", padx=(3, 0))
                self._field_vars[fname] = (fkind, var)
            else:
                var = tk.StringVar(value="" if cur_val is None else str(cur_val))
                ttk.Entry(self.inspector_frame, textvariable=var).grid(row=r, column=1, sticky="ew", padx=4, pady=3)
                self._field_vars[fname] = (fkind, var)

    def _pick_rgba(self, var: tk.StringVar) -> None:
        init_hex, alpha = "#ffffff", 235
        try:
            rgba = DesignerCore.parse_rgba(var.get())
            init_hex, alpha = rgba_to_hex(rgba), rgba[3]
        except Exception:
            pass
        chosen = colorchooser.askcolor(color=init_hex, parent=self)
        if chosen and chosen[0]:
            r, g, b = [int(round(c)) for c in chosen[0]]
            var.set(f"{r},{g},{b},{alpha}")

    def _on_node_type_change(self, _e=None) -> None:
        if not self.selected_skill_id or not self.selected_node_path:
            return
        new_type = self.v_node_type_edit.get()
        try:
            self.core.update_skill_effect(self.selected_skill_id, self.selected_node_path, {"type": new_type})
            self._load_selected_skill()
            self.app.set_status(f"노드 [{self.selected_node_path}] 타입 변경: {new_type}")
        except Exception as ex:
            messagebox.showerror("타입 변경 오류", str(ex))

    # ------------------------------------------------------------------
    # Actions
    # ------------------------------------------------------------------
    def _chosen_add_effect_type(self) -> str:
        raw = self.v_add_effect_type.get()
        return raw.split(" — ")[0].strip()

    def save_slot_config(self) -> None:
        try:
            res = self.core.update_skill_config(
                default_equip_slots=int(self.v_def_slots.get()),
                max_equip_slots=int(self.v_max_slots.get()),
                slot_expand_gold_cost=int(self.v_expand_cost.get()),
            )
            self.app.set_status(f"스킬 슬롯 설정 저장 완료 (기본 {res['default_equip_slots']} / 최대 {res['max_equip_slots']}, 비용 {res['slot_expand_gold_cost']}G)")
            messagebox.showinfo("저장 완료", "스킬 슬롯 설정이 data/skills.json에 저장되었습니다.")
        except Exception as ex:
            messagebox.showerror("설정 오류", str(ex))

    def create_skill_dialog(self) -> None:
        sid = simpledialog.askstring("새 스킬 생성", "스킬 ID (영문/숫자/_):", initialvalue=f"custom_skill_{len(self.core.list_skills())+1}", parent=self)
        if not sid:
            return
        sname = simpledialog.askstring("새 스킬 생성", "스킬 이름:", initialvalue="신규 조합 스킬", parent=self)
        if not sname:
            return
        try:
            self.core.create_skill(sid.strip(), sname.strip(), description="기획자 툴에서 조합한 신규 스킬입니다.")
            self.selected_skill_id = sid.strip()
            self.selected_node_path = None
            self.reload_all()
            self.app.set_status(f"신규 스킬 생성됨: {sid.strip()}")
        except Exception as ex:
            messagebox.showerror("생성 오류", str(ex))

    def duplicate_selected_skill(self) -> None:
        if not self.selected_skill_id:
            return
        new_id = simpledialog.askstring("스킬 복제", "새 스킬 ID:", initialvalue=f"{self.selected_skill_id}_copy", parent=self)
        if not new_id:
            return
        try:
            rec = self.core.duplicate_skill(self.selected_skill_id, new_id.strip())
            self.selected_skill_id = rec["id"]
            self.selected_node_path = None
            self.reload_all()
            self.app.set_status(f"스킬 복제 완료: {rec['id']}")
        except Exception as ex:
            messagebox.showerror("복제 오류", str(ex))

    def delete_selected_skill(self) -> None:
        if not self.selected_skill_id:
            return
        if not messagebox.askyesno("삭제 확인", f"스킬 '{self.selected_skill_id}'을(를) 삭제할까요?"):
            return
        try:
            self.core.delete_skill(self.selected_skill_id)
            self.selected_skill_id = None
            self.selected_node_path = None
            self.reload_all()
            self.app.set_status("스킬이 삭제되었습니다.")
        except Exception as ex:
            messagebox.showerror("삭제 오류", str(ex))

    def _refresh_multi_cost_listbox(self) -> None:
        self.multi_cost_list.delete(0, "end")
        if not self._editing_costs:
            self.multi_cost_list.insert("end", "(무소모)")
            return
        for c in self._editing_costs:
            unit = "초" if c["type"] == "cast" else ""
            self.multi_cost_list.insert("end", f"{c['type']} : {c['amount']}{unit}")

    def _add_multi_cost_entry(self) -> None:
        ct = self.v_multi_cost_type.get().strip()
        try:
            amt = float(self.v_multi_cost_amt.get().strip())
        except ValueError:
            messagebox.showerror("입력 오류", "코스트 수치는 숫자로 입력하세요.")
            return
        if ct == "cast":
            amt = round(max(0.05, min(15.0, amt)), 2)
        else:
            amt = max(1, int(round(amt)))
        self._editing_costs.append({"type": ct, "amount": amt})
        self._refresh_multi_cost_listbox()

    def _remove_multi_cost_entry(self) -> None:
        sel = self.multi_cost_list.curselection()
        if not sel or not self._editing_costs:
            return
        idx = sel[0]
        if 0 <= idx < len(self._editing_costs):
            self._editing_costs.pop(idx)
            self._refresh_multi_cost_listbox()

    def save_skill_meta(self) -> None:
        if not self.selected_skill_id:
            return
        try:
            self.core.update_skill_meta(self.selected_skill_id, {
                "name": self.v_sk_name.get(),
                "description": self.v_sk_desc.get(),
                "icon_art_id": int(self.v_sk_icon.get()),
                "costs": list(self._editing_costs),
                "cooldown": float(self.v_sk_cd.get()),
                "unlock_level": int(self.v_sk_unlock.get()),
            })
            self.reload_all()
            self.app.set_status(f"스킬 기본 정보 저장 완료: {self.selected_skill_id}")
        except Exception as ex:
            messagebox.showerror("저장 오류", str(ex))

    def add_root_effect(self) -> None:
        if not self.selected_skill_id:
            return
        et = self._chosen_add_effect_type()
        try:
            res = self.core.add_skill_effect(self.selected_skill_id, et)
            self.selected_node_path = res["node_path"]
            self.reload_all()
            self.app.set_status(f"루트 효과 추가됨: [{res['node_path']}] {et}")
        except Exception as ex:
            messagebox.showerror("추가 오류", str(ex))

    def add_child_effect(self) -> None:
        if not self.selected_skill_id or not self.selected_node_path:
            messagebox.showinfo("안내", "하위 효과를 붙일 투사체(spawn_projectile) 또는 장판(spawn_zone) 노드를 먼저 선택하세요.")
            return
        et = self._chosen_add_effect_type()
        try:
            res = self.core.add_skill_effect(self.selected_skill_id, et, parent_path=self.selected_node_path)
            self.selected_node_path = res["node_path"]
            self.reload_all()
            self.app.set_status(f"하위 효과 추가됨: [{res['node_path']}] {et}")
        except Exception as ex:
            messagebox.showerror("하위 효과 추가 오류", str(ex))

    def save_selected_effect(self) -> None:
        if not self.selected_skill_id or not self.selected_node_path:
            return
        updates: Dict[str, Any] = {}
        try:
            for fname, (fkind, var) in self._field_vars.items():
                if fkind == "bool":
                    updates[fname] = bool(var.get())
                else:
                    raw = str(var.get()).strip()
                    if raw != "":
                        updates[fname] = raw
            self.core.update_skill_effect(self.selected_skill_id, self.selected_node_path, updates)
            self._load_selected_skill()
            self.app.set_status(f"효과 노드 [{self.selected_node_path}] 저장 완료 (data/skills.json)")
        except Exception as ex:
            messagebox.showerror("속성 저장 오류", str(ex))

    def move_selected_effect(self, direction: str) -> None:
        if not self.selected_skill_id or not self.selected_node_path:
            return
        try:
            res = self.core.move_skill_effect(self.selected_skill_id, self.selected_node_path, direction)
            if res.get("moved"):
                self.selected_node_path = res["node_path"]
                self._load_selected_skill()
                self.app.set_status(f"효과 순서 이동됨: [{self.selected_node_path}]")
        except Exception as ex:
            messagebox.showerror("이동 오류", str(ex))

    def remove_selected_effect(self) -> None:
        if not self.selected_skill_id or not self.selected_node_path:
            return
        try:
            self.core.remove_skill_effect(self.selected_skill_id, self.selected_node_path)
            self.selected_node_path = None
            self.reload_all()
            self.app.set_status("효과 노드가 삭제되었습니다.")
        except Exception as ex:
            messagebox.showerror("삭제 오류", str(ex))

    def validate_skills_ui(self) -> None:
        res = self.core.validate_skills()
        if res["ok"]:
            messagebox.showinfo("스킬 검증 통과", "data/skills.json의 모든 스킬·효과 타입·Art ID·코스트·슬롯 설정이 정상입니다!")
        else:
            messagebox.showwarning("스킬 검증 오류", "\n".join(res["issues"]))


# ======================================================================
# TAB 8: WEAPON HAND-SOCKET EDITOR (무기 손 소켓 편집기)
# ======================================================================
class WeaponSocketTab(ttk.Frame):
    DIR_LABELS = [
        "0: 남 (S ↓)",
        "1: 서남 (SW ↙)",
        "2: 서 (W ←)",
        "3: 서북 (NW ↖)",
        "4: 북 (N ↑)",
        "5: 동북 (NE ↗)",
        "6: 동 (E →)",
        "7: 동남 (SE ↘)",
    ]

    def __init__(self, parent, app: DesignerApp):
        super().__init__(parent)
        self.app = app
        self.core = app.core

        self.sheets_meta: List[Dict[str, Any]] = []
        self.current_art_id: Optional[int] = None
        self.sheet_data: Optional[Dict[str, Any]] = None
        self.sheet_img: Optional[Image.Image] = None

        self.weapons_meta: List[Dict[str, Any]] = []
        self.weapon_img: Optional[Image.Image] = None
        self.weapon_scale: float = 0.95

        self.cur_dir = tk.IntVar(value=0)
        self.cur_frame = tk.IntVar(value=0)
        self.zoom_var = tk.IntVar(value=4)
        self.show_weapon_var = tk.BooleanVar(value=True)
        self.show_crosshair_var = tk.BooleanVar(value=True)
        self.behind_var = tk.BooleanVar(value=False)

        self.x_var = tk.DoubleVar(value=48.0)
        self.y_var = tk.DoubleVar(value=62.4)
        self.angle_var = tk.DoubleVar(value=0.0)

        self.playing = False
        self._play_after_id: Optional[str] = None
        self._canvas_photo: Optional[ImageTk.PhotoImage] = None
        self._syncing_vars = False
        self._dirty = False

        self._build_ui()
        self.reload_all()

    def _build_ui(self) -> None:
        # Top toolbar
        top = ttk.Frame(self)
        top.pack(fill="x", padx=8, pady=(8, 4))

        ttk.Label(top, text="애니메이션 시트:", style="Header.TLabel").pack(side="left", padx=(0, 6))
        self.sheet_combo = ttk.Combobox(top, state="readonly", width=34)
        self.sheet_combo.pack(side="left", padx=(0, 6))
        self.sheet_combo.bind("<<ComboboxSelected>>", lambda _e: self._on_select_sheet())

        ttk.Button(top, text="+ 시트 등록", command=self._add_sheet_dialog).pack(side="left", padx=2)
        ttk.Button(top, text="다른 시트로 복사", command=self._copy_sheet_dialog).pack(side="left", padx=2)

        ttk.Label(top, text="미리보기 무기:", style="Muted.TLabel").pack(side="left", padx=(14, 4))
        self.weapon_combo = ttk.Combobox(top, state="readonly", width=22)
        self.weapon_combo.pack(side="left", padx=(0, 6))
        self.weapon_combo.bind("<<ComboboxSelected>>", lambda _e: self._on_select_weapon())

        ttk.Button(top, text="저장 (weapon_sockets.json)", style="Accent.TButton", command=self.save_current_sheet).pack(side="right", padx=4)

        # Main 3-column body
        body = ttk.Frame(self)
        body.pack(fill="both", expand=True, padx=8, pady=4)

        # Left column: Direction & Frame selector + Playback
        left = ttk.Frame(body, width=220)
        left.pack(side="left", fill="y", padx=(0, 10))
        left.pack_propagate(False)

        ttk.Label(left, text="1. 방향 선택 (Direction8)", style="Header.TLabel").pack(anchor="w", pady=(0, 4))
        for d_idx, lbl in enumerate(self.DIR_LABELS):
            rb = ttk.Radiobutton(
                left, text=lbl, value=d_idx, variable=self.cur_dir,
                command=self._on_dir_or_frame_changed
            )
            rb.pack(anchor="w", pady=1)

        ttk.Separator(left, orient="horizontal").pack(fill="x", pady=8)
        ttk.Label(left, text="2. 프레임 선택 (0 ~ 3)", style="Header.TLabel").pack(anchor="w", pady=(0, 4))
        f_row = ttk.Frame(left)
        f_row.pack(fill="x", pady=2)
        for fi in range(4):
            ttk.Radiobutton(
                f_row, text=f"F{fi}", value=fi, variable=self.cur_frame,
                command=self._on_dir_or_frame_changed
            ).pack(side="left", padx=4)

        self.play_btn = ttk.Button(left, text="▶ 애니메이션 재생", command=self._toggle_play)
        self.play_btn.pack(fill="x", pady=(8, 4))

        ttk.Separator(left, orient="horizontal").pack(fill="x", pady=8)
        ttk.Label(left, text="빠른 작업 도구", style="Header.TLabel").pack(anchor="w", pady=(0, 4))
        ttk.Button(left, text="이전 프레임 값 복사", command=self._copy_prev_frame).pack(fill="x", pady=2)
        ttk.Button(left, text="대칭 미러링 (동→서)", command=lambda: self._mirror_sheet(True)).pack(fill="x", pady=2)
        ttk.Button(left, text="대칭 미러링 (서→동)", command=lambda: self._mirror_sheet(False)).pack(fill="x", pady=2)

        guide = (
            "조작 안내:\n"
            "• 좌클릭/드래그: 손(자루) 위치 지정\n"
            "• 우클릭 드래그: 칼끝 방향 회전\n"
            "• 마우스 휠: 각도 ±5° 미세 조정\n"
            "• 동쪽(SE/E/NE)만 맞춘 뒤\n"
            "  [대칭 미러링]을 누르면 서쪽 자동 완성!"
        )
        ttk.Label(left, text=guide, style="Muted.TLabel", justify="left", wraplength=205).pack(anchor="w", pady=(12, 0))

        # Center column: Interactive Zoomed Canvas
        center = ttk.Frame(body)
        center.pack(side="left", fill="both", expand=True, padx=4)

        c_hdr = ttk.Frame(center)
        c_hdr.pack(fill="x", pady=(0, 4))
        self.canvas_info_lbl = ttk.Label(c_hdr, text="좌클릭: 손 위치 | 우클릭 드래그: 무기 각도", style="Header.TLabel")
        self.canvas_info_lbl.pack(side="left")

        ttk.Checkbutton(c_hdr, text="십자선", variable=self.show_crosshair_var, command=self._render_canvas).pack(side="right", padx=4)
        ttk.Checkbutton(c_hdr, text="무기 표시", variable=self.show_weapon_var, command=self._render_canvas).pack(side="right", padx=4)

        self.canvas = tk.Canvas(center, bg="#141722", highlightthickness=1, highlightbackground="#444b66", width=460, height=460)
        self.canvas.pack(fill="both", expand=True)
        self.canvas.bind("<Button-1>", self._on_canvas_left)
        self.canvas.bind("<B1-Motion>", self._on_canvas_left)
        self.canvas.bind("<Button-3>", self._on_canvas_right)
        self.canvas.bind("<B3-Motion>", self._on_canvas_right)
        self.canvas.bind("<MouseWheel>", self._on_canvas_wheel)
        self.canvas.bind("<Configure>", lambda _e: self._render_canvas())

        # Right column: Fine-tune numeric Inspector
        right = ttk.Frame(body, width=260)
        right.pack(side="right", fill="y", padx=(10, 0))
        right.pack_propagate(False)

        ttk.Label(right, text="소켓 정밀 속성 (원본 픽셀)", style="Header.TLabel").pack(anchor="w", pady=(0, 6))

        def _num_row(label: str, var: tk.DoubleVar, lo: float, hi: float, inc: float):
            row = ttk.Frame(right)
            row.pack(fill="x", pady=4)
            ttk.Label(row, text=label, width=10).pack(side="left")
            sp = tk.Spinbox(
                row, from_=lo, to=hi, increment=inc, textvariable=var, width=10,
                bg=BG_INPUT, fg=FG_TEXT, insertbackground=FG_TEXT, buttonbackground="#343a52",
                command=self._on_inspector_changed
            )
            sp.pack(side="left", padx=4)
            sp.bind("<Return>", lambda _e: self._on_inspector_changed())
            sp.bind("<FocusOut>", lambda _e: self._on_inspector_changed())

        _num_row("손 X (px):", self.x_var, 0.0, 256.0, 0.5)
        _num_row("손 Y (px):", self.y_var, 0.0, 256.0, 0.5)
        _num_row("각도 (°):", self.angle_var, -180.0, 180.0, 1.0)

        # Angle slider
        ttk.Label(right, text="각도 슬라이더 (-180° ~ +180°)", style="Muted.TLabel").pack(anchor="w", pady=(6, 0))
        self.angle_scale = ttk.Scale(right, from_=-180.0, to=180.0, variable=self.angle_var, command=self._on_angle_slider)
        self.angle_scale.pack(fill="x", pady=(2, 8))

        ttk.Checkbutton(
            right, text="몸 뒤로 그리기 (drawBehind / 북쪽 등)",
            variable=self.behind_var, command=self._on_inspector_changed
        ).pack(anchor="w", pady=4)

        ttk.Separator(right, orient="horizontal").pack(fill="x", pady=10)
        ttk.Label(right, text="현재 방향 4프레임 요약", style="Header.TLabel").pack(anchor="w", pady=(0, 4))
        self.summary_txt = tk.Text(
            right, height=10, bg=BG_INPUT, fg=FG_TEXT, relief="flat",
            font=("Consolas", 9), state="disabled"
        )
        self.summary_txt.pack(fill="both", expand=True)

    def reload_all(self) -> None:
        self.sheets_meta = self.core.list_weapon_socket_sheets()
        vals = [f"[{s['art_id']}] {s['name']} ({s['frame_width']}x{s['frame_height']})" for s in self.sheets_meta]
        self.sheet_combo["values"] = vals

        # Load weapon items for live preview
        items = self.core._read_json("data/items.json").get("items", [])
        art_map = {e["art_id"]: e["path"] for e in self.core.list_art_mappings()}
        self.weapons_meta = []
        for it in items:
            if it.get("type") == "weapon":
                vis = it.get("visual") or {}
                wid = int(vis.get("weapon_art_id") or it.get("art_id") or 0)
                wsc = float(vis.get("weapon_scale", 0.95))
                if wid in art_map:
                    self.weapons_meta.append({
                        "id": it["id"],
                        "name": it.get("name", it["id"]),
                        "art_id": wid,
                        "scale": wsc,
                        "path": art_map[wid],
                    })
        self.weapon_combo["values"] = [f"[{w['art_id']}] {w['name']}" for w in self.weapons_meta]
        if self.weapons_meta and self.weapon_combo.current() < 0:
            # Prefer 환도 (504) if available
            pref = next((i for i, w in enumerate(self.weapons_meta) if w["art_id"] == 504), 0)
            self.weapon_combo.current(pref)
            self._on_select_weapon()

        if self.sheets_meta:
            sel = 0
            if self.current_art_id is not None:
                for i, s in enumerate(self.sheets_meta):
                    if s["art_id"] == self.current_art_id:
                        sel = i
                        break
            else:
                # Default to 103 (Attack - Pure Slash) if present
                sel = next((i for i, s in enumerate(self.sheets_meta) if s["art_id"] == 103), 0)
            self.sheet_combo.current(sel)
            self._on_select_sheet()

    def _on_select_weapon(self) -> None:
        idx = self.weapon_combo.current()
        if idx < 0 or idx >= len(self.weapons_meta):
            self.weapon_img = None
            return
        w = self.weapons_meta[idx]
        p = self.core.root / w["path"]
        self.weapon_scale = w["scale"]
        if p.exists():
            with Image.open(p) as im:
                self.weapon_img = im.convert("RGBA")
        else:
            self.weapon_img = None
        self._render_canvas()

    def _on_select_sheet(self) -> None:
        idx = self.sheet_combo.current()
        if idx < 0 or idx >= len(self.sheets_meta):
            return
        aid = self.sheets_meta[idx]["art_id"]
        self.current_art_id = aid
        self.sheet_data = self.core.get_weapon_socket_sheet(aid)
        self._dirty = False
        p = self.core.root / self.sheet_data.get("path", "")
        if p.exists():
            with Image.open(p) as im:
                self.sheet_img = im.convert("RGBA")
        else:
            self.sheet_img = None
        self._load_current_frame_to_vars()
        self._render_canvas()

    def _cur_socket_dict(self) -> Optional[Dict[str, Any]]:
        if not self.sheet_data:
            return None
        d = str(self.cur_dir.get())
        f = self.cur_frame.get()
        socks = self.sheet_data.setdefault("sockets", {})
        arr = socks.setdefault(d, [{"x": 48.0, "y": 62.4, "angle": 0.0, "behind": False} for _ in range(4)])
        while len(arr) <= f:
            arr.append({"x": 48.0, "y": 62.4, "angle": 0.0, "behind": False})
        return arr[f]

    def _load_current_frame_to_vars(self) -> None:
        sock = self._cur_socket_dict()
        if not sock:
            return
        self._syncing_vars = True
        try:
            self.x_var.set(round(float(sock.get("x", 48.0)), 1))
            self.y_var.set(round(float(sock.get("y", 62.4)), 1))
            self.angle_var.set(round(float(sock.get("angle", 0.0)), 1))
            self.behind_var.set(bool(sock.get("behind", False)))
        finally:
            self._syncing_vars = False
        self._refresh_summary()

    def _on_dir_or_frame_changed(self) -> None:
        self._load_current_frame_to_vars()
        self._render_canvas()

    def _on_angle_slider(self, _val=None) -> None:
        if self._syncing_vars:
            return
        self.angle_var.set(round(float(self.angle_var.get()), 1))
        self._on_inspector_changed()

    def _on_inspector_changed(self) -> None:
        if self._syncing_vars:
            return
        sock = self._cur_socket_dict()
        if not sock:
            return
        try:
            sock["x"] = round(float(self.x_var.get()), 1)
            sock["y"] = round(float(self.y_var.get()), 1)
            sock["angle"] = self.core._normalize_angle_deg(float(self.angle_var.get()))
            sock["behind"] = bool(self.behind_var.get())
            self._dirty = True
            self._refresh_summary()
            self._render_canvas()
        except Exception:
            pass

    def _canvas_transform(self) -> Tuple[int, int, int, int, int]:
        fw = int(self.sheet_data.get("frame_width", 96)) if self.sheet_data else 96
        fh = int(self.sheet_data.get("frame_height", 96)) if self.sheet_data else 96
        cw = max(384, self.canvas.winfo_width())
        ch = max(384, self.canvas.winfo_height())
        scale = max(2, min(6, min((cw - 24) // max(1, fw), (ch - 24) // max(1, fh))))
        dw, dh = fw * scale, fh * scale
        ox = (cw - dw) // 2
        oy = (ch - dh) // 2
        return ox, oy, scale, fw, fh

    def _on_canvas_left(self, event) -> None:
        if not self.sheet_data:
            return
        ox, oy, scale, fw, fh = self._canvas_transform()
        sx = max(0.0, min(float(fw), (event.x - ox) / float(scale)))
        sy = max(0.0, min(float(fh), (event.y - oy) / float(scale)))
        self._syncing_vars = True
        self.x_var.set(round(sx, 1))
        self.y_var.set(round(sy, 1))
        self._syncing_vars = False
        self._on_inspector_changed()

    def _on_canvas_right(self, event) -> None:
        if not self.sheet_data:
            return
        ox, oy, scale, fw, fh = self._canvas_transform()
        cx = (event.x - ox) / float(scale)
        cy = (event.y - oy) / float(scale)
        dx = cx - float(self.x_var.get())
        dy = cy - float(self.y_var.get())
        if math.hypot(dx, dy) < 1.5:
            return
        ang = self.core._normalize_angle_deg(math.degrees(math.atan2(dy, dx)))
        self._syncing_vars = True
        self.angle_var.set(ang)
        self._syncing_vars = False
        self._on_inspector_changed()

    def _on_canvas_wheel(self, event) -> None:
        if not self.sheet_data:
            return
        delta = 5.0 if event.delta > 0 else -5.0
        ang = self.core._normalize_angle_deg(float(self.angle_var.get()) + delta)
        self._syncing_vars = True
        self.angle_var.set(ang)
        self._syncing_vars = False
        self._on_inspector_changed()

    def _render_canvas(self) -> None:
        self.canvas.delete("all")
        if not self.sheet_data:
            return
        ox, oy, scale, fw, fh = self._canvas_transform()
        dw, dh = fw * scale, fh * scale

        # Checkerboard background
        comp = Image.new("RGBA", (dw, dh), (30, 34, 44, 255))
        draw = ImageDraw.Draw(comp)
        tile = max(8, scale * 4)
        for y in range(0, dh, tile):
            for x in range(0, dw, tile):
                col = (196, 202, 210, 255) if ((x // tile + y // tile) % 2 == 0) else (158, 165, 175, 255)
                draw.rectangle([x, y, x + tile - 1, y + tile - 1], fill=col)

        d_idx = self.cur_dir.get()
        f_idx = self.cur_frame.get()
        sock = self._cur_socket_dict() or {"x": fw * 0.5, "y": fh * 0.65, "angle": 0.0, "behind": False}
        hx = float(sock["x"]) * scale
        hy = float(sock["y"]) * scale
        ang = float(sock["angle"])
        behind = bool(sock["behind"])

        def _paste_weapon(target: Image.Image) -> None:
            if not self.show_weapon_var.get() or self.weapon_img is None:
                return
            # In C++ RenderPlayer(): renderWidth = 48 while frameWidth = 96 -> weapon dst is 2x in 96x96 cell space!
            w_mult = (fw / 48.0) * self.weapon_scale * scale
            sw = max(4, int(round(self.weapon_img.width * w_mult)))
            sh = max(4, int(round(self.weapon_img.height * w_mult)))
            w_scaled = self.weapon_img.resize((sw, sh), Image.Resampling.NEAREST)
            piv_x, piv_y = sw * 0.24, sh * 0.76
            pad_sz = max(sw, sh) * 2 + 16
            mid = pad_sz // 2
            tmp = Image.new("RGBA", (pad_sz, pad_sz), (0, 0, 0, 0))
            tmp.alpha_composite(w_scaled, (int(round(mid - piv_x)), int(round(mid - piv_y))))
            rot_cw = ang + 45.0
            rot_img = tmp.rotate(-rot_cw, resample=Image.Resampling.NEAREST, expand=False)
            target.alpha_composite(rot_img, (int(round(hx - mid)), int(round(hy - mid))))

        if behind:
            _paste_weapon(comp)

        if self.sheet_img is not None:
            x0, y0 = f_idx * fw, d_idx * fh
            if x0 + fw <= self.sheet_img.width and y0 + fh <= self.sheet_img.height:
                cell_crop = self.sheet_img.crop((x0, y0, x0 + fw, y0 + fh))
                cell_scaled = cell_crop.resize((dw, dh), Image.Resampling.NEAREST)
                comp.alpha_composite(cell_scaled, (0, 0))

        if not behind:
            _paste_weapon(comp)

        if self.show_crosshair_var.get():
            cd = ImageDraw.Draw(comp)
            r = max(5, scale + 2)
            cd.line([(hx - r * 2, hy), (hx + r * 2, hy)], fill=(255, 65, 65, 235), width=2)
            cd.line([(hx, hy - r * 2), (hx, hy + r * 2)], fill=(255, 65, 65, 235), width=2)
            cd.ellipse([hx - 4, hy - 4, hx + 4, hy + 4], outline=(255, 235, 90, 255), width=2)
            # Direction arrow along weapon angle
            rad = math.radians(ang)
            ax = hx + math.cos(rad) * (scale * 9)
            ay = hy + math.sin(rad) * (scale * 9)
            cd.line([(hx, hy), (ax, ay)], fill=(255, 225, 70, 220), width=2)

        self._canvas_photo = ImageTk.PhotoImage(comp)
        self.canvas.create_image(ox, oy, anchor="nw", image=self._canvas_photo)
        dirty_tag = " [미저장]" if self._dirty else ""
        self.canvas_info_lbl.config(
            text=f"Art {self.current_art_id} | {self.DIR_LABELS[d_idx]} | F{f_idx} | X={sock['x']}, Y={sock['y']}, 각도={sock['angle']}°{dirty_tag}"
        )

    def _refresh_summary(self) -> None:
        if not self.sheet_data:
            return
        d = str(self.cur_dir.get())
        arr = self.sheet_data.get("sockets", {}).get(d, [])
        lines = [f"방향 {self.DIR_LABELS[self.cur_dir.get()]}:"]
        for fi, item in enumerate(arr):
            mark = "▶" if fi == self.cur_frame.get() else " "
            bh = "뒤" if item.get("behind") else "앞"
            lines.append(f"{mark} F{fi}: ({item.get('x', 0):5.1f}, {item.get('y', 0):5.1f}) {item.get('angle', 0):6.1f}° [{bh}]")
        self.summary_txt.config(state="normal")
        self.summary_txt.delete("1.0", "end")
        self.summary_txt.insert("1.0", "\n".join(lines))
        self.summary_txt.config(state="disabled")

    def _toggle_play(self) -> None:
        self.playing = not self.playing
        self.play_btn.config(text="⏸ 정지" if self.playing else "▶ 애니메이션 재생")
        if self.playing:
            self._tick_play()
        elif self._play_after_id:
            self.after_cancel(self._play_after_id)
            self._play_after_id = None

    def _tick_play(self) -> None:
        if not self.playing:
            return
        self.cur_frame.set((self.cur_frame.get() + 1) % 4)
        self._on_dir_or_frame_changed()
        self._play_after_id = self.after(140, self._tick_play)

    def _copy_prev_frame(self) -> None:
        if not self.sheet_data:
            return
        f = self.cur_frame.get()
        prev_f = (f - 1) % 4
        d = str(self.cur_dir.get())
        arr = self.sheet_data.get("sockets", {}).get(d, [])
        if len(arr) > max(f, prev_f):
            arr[f] = copy.deepcopy(arr[prev_f])
            self._dirty = True
            self._load_current_frame_to_vars()
            self._render_canvas()
            self.app.set_status(f"F{prev_f} 소켓을 F{f}로 복사했습니다.")

    def _mirror_sheet(self, from_right: bool) -> None:
        if self.current_art_id is None or not self.sheet_data:
            return
        self.save_current_sheet(silent=True)
        res = self.core.mirror_weapon_sockets(self.current_art_id, from_right=from_right)
        self._on_select_sheet()
        self.app.set_status(f"Art {self.current_art_id} 대칭 미러링 완료: {', '.join(res['mirrored'])}")

    def _add_sheet_dialog(self) -> None:
        raw_id = simpledialog.askinteger("새 시트 등록", "등록할 캐릭터 애니메이션 Art ID를 입력하세요 (예: 107):", parent=self)
        if raw_id is None:
            return
        name = simpledialog.askstring("시트 이름", "표시 이름 (예: 도술 영창):", initialvalue=f"Art {raw_id}", parent=self) or f"Art {raw_id}"
        try:
            self.core.register_weapon_socket_sheet(raw_id, name=name)
            self.current_art_id = raw_id
            self.reload_all()
            self.app.set_status(f"Art {raw_id} 소켓 시트를 등록했습니다.")
        except Exception as ex:
            messagebox.showerror("시트 등록 오류", str(ex))

    def _copy_sheet_dialog(self) -> None:
        if self.current_art_id is None:
            return
        dst_id = simpledialog.askinteger(
            "다른 시트로 전체 복사",
            f"현재 시트(Art {self.current_art_id})의 8방향×4프레임 소켓 전체를 복사할 대상 Art ID (예: 105):",
            parent=self,
        )
        if dst_id is None:
            return
        try:
            self.save_current_sheet(silent=True)
            self.core.copy_weapon_socket_sheet(self.current_art_id, dst_id)
            self.app.set_status(f"Art {self.current_art_id} → Art {dst_id} 소켓 전체 복사 완료!")
            messagebox.showinfo("복사 완료", f"Art {self.current_art_id}의 모든 소켓을 Art {dst_id}로 복사했습니다.")
        except Exception as ex:
            messagebox.showerror("복사 오류", str(ex))

    def save_current_sheet(self, silent: bool = False) -> None:
        if self.current_art_id is None or not self.sheet_data:
            return
        self.core.save_weapon_socket_sheet(self.current_art_id, self.sheet_data)
        self._dirty = False
        self._render_canvas()
        if not silent:
            self.app.set_status(f"Art {self.current_art_id} 무기 손 소켓 저장 완료 (data/weapon_sockets.json)")


# ======================================================================
# TAB 9: ART STAGE REVIEW & CANDIDATE SELECTION (아트 시안 검토)
# ======================================================================
class ArtStageReviewTab(ttk.Frame):
    def __init__(self, parent, app: DesignerApp):
        super().__init__(parent)
        self.app = app
        self.core = app.core

        self.status_filter = tk.StringVar(value="active")  # active | review | hold | approved | all
        self.cat_filter = tk.StringVar(value="all")
        self.search_var = tk.StringVar(value="")
        self.zoom_var = tk.StringVar(value="맞춤")
        self.note_var = tk.StringVar(value="")

        self.sessions: List[Dict[str, Any]] = []
        self.current_session_id: Optional[str] = None
        self.current_manifest: Optional[Dict[str, Any]] = None
        self.cand_vars: Dict[str, tk.BooleanVar] = {}
        self._preview_pil: Optional[Image.Image] = None
        self._preview_photo: Optional[ImageTk.PhotoImage] = None

        self._build_ui()
        self.reload_all()

    def _build_ui(self) -> None:
        # Top filter & batch action bar
        top = ttk.Frame(self, padding=(8, 6))
        top.pack(fill="x")

        ttk.Label(top, text="상태:").pack(side="left", padx=(0, 4))
        for val, lbl in [
            ("active", "검토+보류"),
            ("review", "검토중"),
            ("hold", "보류"),
            ("approved", "승인됨"),
            ("all", "전체"),
        ]:
            ttk.Radiobutton(
                top, text=lbl, variable=self.status_filter, value=val, command=self.reload_all
            ).pack(side="left", padx=3)

        ttk.Label(top, text="  분류:").pack(side="left", padx=(8, 2))
        cat_cb = ttk.Combobox(
            top,
            state="readonly",
            width=10,
            textvariable=self.cat_filter,
            values=["all"] + list(ART_CATEGORIES.keys()),
        )
        cat_cb.pack(side="left", padx=(0, 6))
        cat_cb.bind("<<ComboboxSelected>>", lambda _e: self._apply_filters())

        ttk.Label(top, text="검색:").pack(side="left", padx=(4, 2))
        srch = ttk.Entry(top, textvariable=self.search_var, width=18)
        srch.pack(side="left", padx=(0, 6))
        srch.bind("<KeyRelease>", lambda _e: self._apply_filters())

        ttk.Button(top, text="새로고침", command=self.reload_all).pack(side="left", padx=3)

        ttk.Button(
            top, text="검토 결과 복사 (채팅용)", command=self._copy_decisions_summary
        ).pack(side="right", padx=4)
        ttk.Button(
            top, text="선택 완료 전체 일괄 승격", style="Accent.TButton", command=self._apply_all_decisions
        ).pack(side="right", padx=4)

        # Main horizontal split: Left session list | Right preview + candidate selector
        body = ttk.PanedWindow(self, orient="horizontal")
        body.pack(fill="both", expand=True, padx=8, pady=(0, 6))

        # --- LEFT PANE: Session list ---
        left = ttk.Frame(body, width=395)
        body.add(left, weight=0)

        self.summary_label = ttk.Label(left, text="채택 0 | 보류 0 | 미정 0", style="Header.TLabel")
        self.summary_label.pack(anchor="w", padx=6, pady=(2, 4))

        cols = ("session", "cat", "art_id", "decision")
        self.tree = ttk.Treeview(left, columns=cols, show="headings", selectmode="browse")
        self.tree.heading("session", text="세션 ID")
        self.tree.heading("cat", text="분류")
        self.tree.heading("art_id", text="ID")
        self.tree.heading("decision", text="검토 결정")
        self.tree.column("session", width=180, anchor="w")
        self.tree.column("cat", width=62, anchor="center")
        self.tree.column("art_id", width=44, anchor="center")
        self.tree.column("decision", width=98, anchor="center")

        yscroll = ttk.Scrollbar(left, orient="vertical", command=self.tree.yview)
        self.tree.configure(yscrollcommand=yscroll.set)
        self.tree.pack(side="left", fill="both", expand=True, padx=(4, 0), pady=(0, 4))
        yscroll.pack(side="left", fill="y", pady=(0, 4))
        self.tree.bind("<<TreeviewSelect>>", self._on_select_row)

        nav = ttk.Frame(left)
        nav.pack(side="bottom", fill="x", padx=4, pady=(0, 4))
        # Place nav above tree via pack order fix: pack nav before tree? Keep separate bottom strip in left_outer
        nav.pack_forget()

        # Quick nav bar below tree using a dedicated footer in left frame
        left_footer = ttk.Frame(self, padding=(8, 2))
        left_footer.pack(fill="x", side="bottom")
        ttk.Button(left_footer, text="◀ 이전 세션", command=lambda: self._step_session(-1)).pack(side="left", padx=3)
        ttk.Button(left_footer, text="다음 세션 ▶", command=lambda: self._step_session(1)).pack(side="left", padx=3)
        ttk.Button(left_footer, text="다음 미정 세션 ▶▶", command=self._jump_next_undecided).pack(side="left", padx=(6, 12))
        self.footer_hint = ttk.Label(
            left_footer,
            text="preview_sheet를 보고 A/B/C 중 1개·복수 선택 또는 전부 보류를 저장한 뒤, 일괄 승격하거나 검토 결과를 복사해 채팅에 붙여넣으세요.",
            style="Muted.TLabel",
        )
        self.footer_hint.pack(side="left", padx=6)

        # --- RIGHT PANE: Preview Viewer + Candidate Decision Panel ---
        right = ttk.Frame(body)
        body.add(right, weight=1)

        # Header meta bar
        meta_bar = ttk.Frame(right, padding=(6, 4))
        meta_bar.pack(fill="x")
        self.meta_title = ttk.Label(meta_bar, text="세션을 선택하세요", style="Header.TLabel")
        self.meta_title.pack(side="left")

        ttk.Button(meta_bar, text="폴더 열기", command=self._open_session_folder).pack(side="right", padx=3)
        ttk.Button(meta_bar, text="프리뷰 재생성", command=self._rebuild_preview).pack(side="right", padx=3)
        zoom_cb = ttk.Combobox(
            meta_bar, state="readonly", width=7, textvariable=self.zoom_var,
            values=["맞춤", "100%", "150%", "200%"]
        )
        zoom_cb.pack(side="right", padx=(4, 6))
        zoom_cb.bind("<<ComboboxSelected>>", lambda _e: self._render_preview())
        ttk.Label(meta_bar, text="확대:").pack(side="right")

        self.meta_sub = ttk.Label(right, text="", style="Muted.TLabel")
        self.meta_sub.pack(anchor="w", padx=8, pady=(0, 4))

        # Preview canvas with scrollbars
        pv_frame = ttk.Frame(right)
        pv_frame.pack(fill="both", expand=True, padx=6, pady=(0, 6))
        self.pv_canvas = tk.Canvas(pv_frame, bg="#141620", highlightthickness=1, highlightbackground="#394058")
        pv_v = ttk.Scrollbar(pv_frame, orient="vertical", command=self.pv_canvas.yview)
        pv_h = ttk.Scrollbar(pv_frame, orient="horizontal", command=self.pv_canvas.xview)
        self.pv_canvas.configure(yscrollcommand=pv_v.set, xscrollcommand=pv_h.set)
        self.pv_canvas.grid(row=0, column=0, sticky="nsew")
        pv_v.grid(row=0, column=1, sticky="ns")
        pv_h.grid(row=1, column=0, sticky="ew")
        pv_frame.rowconfigure(0, weight=1)
        pv_frame.columnconfigure(0, weight=1)
        self.pv_canvas.bind("<Configure>", lambda _e: self._render_preview())

        # Bottom decision panel
        dec_box = ttk.LabelFrame(right, text="후보 선택 (1개 · 복수 선택 · 전부 보류)", padding=(10, 8))
        dec_box.pack(fill="x", padx=6, pady=(0, 4))

        # Quick select helpers
        qrow = ttk.Frame(dec_box)
        qrow.pack(fill="x", pady=(0, 6))
        ttk.Button(qrow, text="전부 선택 (A+B+C)", command=self._check_all_candidates).pack(side="left", padx=(0, 6))
        ttk.Button(qrow, text="선택 해제", command=self._clear_all_candidates).pack(side="left", padx=(0, 12))
        self.decision_badge = ttk.Label(qrow, text="현재 결정: -", style="Header.TLabel")
        self.decision_badge.pack(side="left", padx=6)

        # Dynamic candidate checkboxes container
        self.cand_frame = ttk.Frame(dec_box)
        self.cand_frame.pack(fill="x", pady=(0, 8))

        # Feedback / hold reason note
        nrow = ttk.Frame(dec_box)
        nrow.pack(fill="x", pady=(0, 8))
        ttk.Label(nrow, text="메모 / 수정 피드백:").pack(side="left", padx=(0, 6))
        ttk.Entry(nrow, textvariable=self.note_var).pack(side="left", fill="x", expand=True)

        # Save / Hold / Promote action buttons
        arow = ttk.Frame(dec_box)
        arow.pack(fill="x")
        ttk.Button(
            arow, text="선택안 저장 & 다음 ▶", style="Accent.TButton", command=lambda: self._save_select(advance=True)
        ).pack(side="left", padx=(0, 6))
        ttk.Button(
            arow, text="선택안 저장", command=lambda: self._save_select(advance=False)
        ).pack(side="left", padx=(0, 10))
        ttk.Button(
            arow, text="전부 보류 (Hold) & 다음 ▶", command=lambda: self._save_hold(advance=True)
        ).pack(side="left", padx=(0, 6))
        ttk.Button(
            arow, text="결정 초기화", command=self._reset_decision
        ).pack(side="left", padx=(0, 12))
        ttk.Button(
            arow, text="현재 세션 즉시 승격 (assets/ 반영)", command=self._promote_current_now
        ).pack(side="right", padx=3)

    def _format_decision_label(self, row: Dict[str, Any]) -> str:
        st = row.get("status", "review")
        if st == "approved":
            cands = row.get("approved_candidates") or []
            return f"★ 승인:{'+'.join(cands) if cands else (row.get('approved_candidate') or '-')}"
        dec = row.get("review_decision", "pending")
        sel = row.get("selected_candidates") or []
        if dec == "select" and sel:
            return f"✓ {'+'.join(sel)}"
        if dec == "hold" or st == "hold":
            return "⏸ 보류"
        return "· 미정"

    def reload_all(self, keep_session_id: Optional[str] = None) -> None:
        target_sid = keep_session_id or self.current_session_id
        self.sessions = self.core.list_art_stage_sessions(status=self.status_filter.get())
        self._apply_filters(keep_session_id=target_sid)
        self._update_summary_counts()

    def _update_summary_counts(self) -> None:
        summary = self.core.get_art_stage_decisions(status="active")
        c = summary["counts"]
        self.summary_label.configure(
            text=f"검토 대기 중 — 채택 {c['selected']}건 | 보류 {c['hold']}건 | 미정 {c['undecided']}건"
        )

    def _apply_filters(self, keep_session_id: Optional[str] = None) -> None:
        cat = self.cat_filter.get()
        q = self.search_var.get().strip().lower()
        self.tree.delete(*self.tree.get_children())

        visible_ids: List[str] = []
        for row in self.sessions:
            if cat != "all" and row.get("category") != cat:
                continue
            if q:
                hay = f"{row['session_id']} {row.get('concept','')} {row.get('art_id','')} {row.get('category','')}".lower()
                if q not in hay:
                    continue
            aid = str(row["art_id"]) if row.get("art_id") is not None else "-"
            dec_lbl = self._format_decision_label(row)
            self.tree.insert("", "end", iid=row["session_id"], values=(row["session_id"], row.get("category", ""), aid, dec_lbl))
            visible_ids.append(row["session_id"])

        if keep_session_id and keep_session_id in visible_ids:
            self.tree.selection_set(keep_session_id)
            self.tree.see(keep_session_id)
            self._load_session(keep_session_id)
        elif visible_ids:
            self.tree.selection_set(visible_ids[0])
            self._load_session(visible_ids[0])
        else:
            self.current_session_id = None
            self.current_manifest = None
            self._preview_pil = None
            self.pv_canvas.delete("all")
            self.meta_title.configure(text="표시할 검토 세션이 없습니다")
            self.meta_sub.configure(text="")
            self.decision_badge.configure(text="현재 결정: -")
            for w in self.cand_frame.winfo_children():
                w.destroy()

    def _on_select_row(self, _event=None) -> None:
        sel = self.tree.selection()
        if not sel:
            return
        self._load_session(sel[0])

    def _load_session(self, session_id: str) -> None:
        try:
            manifest = self.core.get_art_stage_session(session_id)
        except Exception as ex:
            self.app.set_status(f"세션 로드 실패: {ex}")
            return

        self.current_session_id = session_id
        self.current_manifest = manifest
        aid = manifest.get("art_id")
        req = manifest.get("fulfill_request_id") or "-"
        self.meta_title.configure(
            text=f"{session_id}  |  {manifest.get('category','')}  |  Art ID: {aid if aid is not None else 'auto'}  |  {manifest.get('target_size','')}"
        )
        self.meta_sub.configure(
            text=f"REQ: {req}  |  상태: {manifest.get('status','review')}  |  컨셉: {manifest.get('concept','')}"
        )
        self.note_var.set(manifest.get("review_note", ""))

        # Load preview_sheet.png
        pv_rel = manifest.get("preview_path")
        if pv_rel and (self.core.root / pv_rel).exists():
            with Image.open(self.core.root / pv_rel) as im:
                self._preview_pil = im.convert("RGBA")
        else:
            self._preview_pil = None
        self._render_preview()

        # Rebuild candidate checkboxes
        for w in self.cand_frame.winfo_children():
            w.destroy()
        self.cand_vars.clear()

        saved_sel = set(manifest.get("selected_candidates", []))
        if not saved_sel and manifest.get("approved_candidates"):
            saved_sel = set(manifest["approved_candidates"])
        elif not saved_sel and manifest.get("approved_candidate"):
            saved_sel = {x.strip() for x in str(manifest["approved_candidate"]).split(",") if x.strip()}

        for idx, c in enumerate(manifest.get("candidates", [])):
            lbl = c["label"]
            var = tk.BooleanVar(value=(lbl in saved_sel))
            self.cand_vars[lbl] = var
            desc = c.get("prompt") or c.get("notes") or c.get("size", "")
            short_desc = desc if len(desc) <= 72 else (desc[:69] + "...")
            cb = ttk.Checkbutton(
                self.cand_frame,
                text=f"  {lbl}  ({c.get('size','')})  —  {short_desc}",
                variable=var,
                command=self._update_decision_badge,
            )
            cb.grid(row=idx, column=0, sticky="w", pady=2)

        self._update_decision_badge()

    def _checked_candidates(self) -> List[str]:
        return [lbl for lbl, v in self.cand_vars.items() if v.get()]

    def _update_decision_badge(self) -> None:
        if not self.current_manifest:
            self.decision_badge.configure(text="현재 결정: -")
            return
        checked = self._checked_candidates()
        st = self.current_manifest.get("status", "review")
        dec = self.current_manifest.get("review_decision", "pending")
        if checked:
            mode_txt = "단일 채택" if len(checked) == 1 else f"복수 채택 ({len(checked)}종)"
            self.decision_badge.configure(text=f"체크됨: {', '.join(checked)} [{mode_txt}]  (저장 상태: {st}/{dec})")
        elif dec == "hold" or st == "hold":
            self.decision_badge.configure(text="현재 결정: ⏸ 전부 보류 (Hold)")
        else:
            self.decision_badge.configure(text="현재 결정: 체크된 후보 없음 (미정 또는 보류)")

    def _render_preview(self) -> None:
        self.pv_canvas.delete("all")
        if self._preview_pil is None:
            self.pv_canvas.create_text(240, 120, text="preview_sheet.png 없음 ('프리뷰 재생성' 클릭)", fill=FG_MUTED, font=("Malgun Gothic", 11))
            return
        im = self._preview_pil
        mode = self.zoom_var.get()
        if mode == "맞춤":
            cw = max(320, self.pv_canvas.winfo_width() - 16)
            ch = max(200, self.pv_canvas.winfo_height() - 16)
            scale = min(cw / float(im.width), ch / float(im.height), 1.5)
            nw, nh = max(1, int(im.width * scale)), max(1, int(im.height * scale))
            resample = Image.Resampling.NEAREST if scale >= 1.0 else Image.Resampling.LANCZOS
        else:
            pct = float(mode.replace("%", "")) / 100.0
            nw, nh = max(1, int(im.width * pct)), max(1, int(im.height * pct))
            resample = Image.Resampling.NEAREST
        disp = im.resize((nw, nh), resample)
        self._preview_photo = ImageTk.PhotoImage(disp)
        self.pv_canvas.create_image(10, 10, anchor="nw", image=self._preview_photo)
        self.pv_canvas.configure(scrollregion=(0, 0, nw + 20, nh + 20))

    def _check_all_candidates(self) -> None:
        for v in self.cand_vars.values():
            v.set(True)
        self._update_decision_badge()

    def _clear_all_candidates(self) -> None:
        for v in self.cand_vars.values():
            v.set(False)
        self._update_decision_badge()

    def _save_select(self, advance: bool = False) -> None:
        if not self.current_session_id:
            return
        chosen = self._checked_candidates()
        if not chosen:
            messagebox.showwarning("후보 미선택", "채택할 후보(A/B/C 등)를 1개 이상 체크하거나, '전부 보류' 버튼을 눌러주세요.")
            return
        try:
            res = self.core.set_art_stage_decision(
                self.current_session_id, "select", chosen, note=self.note_var.get()
            )
            self.app.set_status(f"[{res['session_id']}] 채택 저장: {', '.join(res['selected_candidates'])}")
            sid = self.current_session_id
            self.reload_all(keep_session_id=sid)
            if advance:
                self._jump_next_undecided()
        except Exception as ex:
            messagebox.showerror("저장 오류", str(ex))

    def _save_hold(self, advance: bool = False) -> None:
        if not self.current_session_id:
            return
        try:
            self._clear_all_candidates()
            res = self.core.set_art_stage_decision(
                self.current_session_id, "hold", [], note=self.note_var.get()
            )
            self.app.set_status(f"[{res['session_id']}] 전부 보류(Hold) 처리 완료")
            sid = self.current_session_id
            self.reload_all(keep_session_id=sid)
            if advance:
                self._jump_next_undecided()
        except Exception as ex:
            messagebox.showerror("보류 저장 오류", str(ex))

    def _reset_decision(self) -> None:
        if not self.current_session_id:
            return
        try:
            self._clear_all_candidates()
            self.note_var.set("")
            self.core.set_art_stage_decision(self.current_session_id, "pending", [], note="")
            self.app.set_status(f"[{self.current_session_id}] 검토 결정을 미정 상태로 초기화했습니다.")
            self.reload_all(keep_session_id=self.current_session_id)
        except Exception as ex:
            messagebox.showerror("초기화 오류", str(ex))

    def _step_session(self, delta: int) -> None:
        items = list(self.tree.get_children())
        if not items:
            return
        if self.current_session_id in items:
            idx = (items.index(self.current_session_id) + delta) % len(items)
        else:
            idx = 0
        nxt = items[idx]
        self.tree.selection_set(nxt)
        self.tree.see(nxt)
        self._load_session(nxt)

    def _jump_next_undecided(self) -> None:
        items = list(self.tree.get_children())
        if not items:
            return
        row_map = {r["session_id"]: r for r in self.sessions}
        start = (items.index(self.current_session_id) + 1) if self.current_session_id in items else 0
        ordered = items[start:] + items[:start]
        for sid in ordered:
            r = row_map.get(sid)
            if r and r.get("status") == "review" and r.get("review_decision") == "pending":
                self.tree.selection_set(sid)
                self.tree.see(sid)
                self._load_session(sid)
                return
        self.app.set_status("모든 검토 세션의 결정(채택/보류)이 완료되었습니다! '일괄 승격' 또는 '검토 결과 복사'를 실행하세요.")

    def _rebuild_preview(self) -> None:
        if not self.current_session_id:
            return
        try:
            self.core.rebuild_art_stage_preview(self.current_session_id)
            self._load_session(self.current_session_id)
            self.app.set_status(f"[{self.current_session_id}] preview_sheet.png 재생성 완료")
        except Exception as ex:
            messagebox.showerror("프리뷰 오류", str(ex))

    def _open_session_folder(self) -> None:
        if not self.current_session_id:
            return
        sdir = self.core.staging_dir / self.current_session_id
        if sdir.exists():
            try:
                os.startfile(str(sdir))
            except Exception as ex:
                messagebox.showinfo("폴더 경로", f"{sdir}\n({ex})")

    def _copy_decisions_summary(self) -> None:
        summary = self.core.get_art_stage_decisions(status="active")
        txt = summary["summary_text"]
        self.clipboard_clear()
        self.clipboard_append(txt)
        self.update()
        self.app.set_status("검토 결과 요약을 클립보드에 복사했습니다!")
        messagebox.showinfo("검토 결과 복사 완료", txt)

    def _promote_current_now(self) -> None:
        if not self.current_session_id:
            return
        chosen = self._checked_candidates()
        if not chosen:
            messagebox.showwarning("후보 미선택", "승격할 후보를 1개 이상 체크해주세요.")
            return
        extra_note = "\n(복수 선택: 첫 번째 후보는 지정 Art ID로, 나머지 후보는 같은 카테고리의 다음 빈 Art ID로 자동 등록됩니다.)" if len(chosen) > 1 else ""
        if not messagebox.askyesno(
            "즉시 승격 확인",
            f"[{self.current_session_id}]의 선택안({', '.join(chosen)})을 정식 assets/에 반영할까요?{extra_note}",
        ):
            return
        try:
            res = self.core.approve_art_stage_multi(self.current_session_id, chosen, overwrite=True)
            ids = ", ".join(str(u["art_id"]) for u in res["uploads"])
            self.app.set_status(f"[{self.current_session_id}] 정식 승격 완료 → Art ID: {ids}")
            self.reload_all(keep_session_id=self.current_session_id)
            messagebox.showinfo("승격 완료", f"정식 반영 완료!\nArt ID: {ids}\n({len(res['uploads'])}건 업로드)")
        except Exception as ex:
            messagebox.showerror("승격 오류", str(ex))

    def _apply_all_decisions(self) -> None:
        summary = self.core.get_art_stage_decisions(status="active")
        sel_rows = summary["selected"]
        if not sel_rows:
            messagebox.showinfo("승격 대상 없음", "채택 저장된 세션이 없습니다. 먼저 후보를 체크하고 '선택안 저장'을 눌러주세요.")
            return
        msg = (
            f"채택 저장된 {len(sel_rows)}개 세션을 정식 assets/에 일괄 승격할까요?\n"
            f"(보류 {len(summary['hold'])}건, 미정 {len(summary['undecided'])}건은 그대로 유지됩니다.)"
        )
        if not messagebox.askyesno("일괄 승격 확인", msg):
            return
        try:
            res = self.core.apply_art_stage_decisions(overwrite=True)
            self.reload_all()
            self.app.set_status(f"일괄 승격 완료: {res['promoted_count']}개 세션 정식 반영!")
            messagebox.showinfo(
                "일괄 승격 완료",
                f"총 {res['promoted_count']}개 세션을 assets/에 승격했습니다.\n"
                f"보류 유지: {len(res['skipped_hold'])}건 | 미정 유지: {len(res['skipped_pending'])}건",
            )
        except Exception as ex:
            messagebox.showerror("일괄 승격 오류", str(ex))


class MonsterBalanceTab(ttk.Frame):
    """Tab 10: Region Expected-Level, Monster EXP/Drops, Quest Rewards & Cumulative EXP Curve Simulator."""

    def __init__(self, parent: tk.Widget, app: "DesignerApp") -> None:
        super().__init__(parent)
        self.app = app
        self.core = app.core
        self._mon_by_id: Dict[str, Dict[str, Any]] = {}
        self._item_choices: List[Tuple[str, str]] = []
        self._kills_overrides: Dict[str, int] = {}
        self._sim_stages_by_map: Dict[str, Dict[str, Any]] = {}
        self._build_ui()
        self.reload_all()

    def _build_ui(self) -> None:
        top = ttk.Frame(self)
        top.pack(fill="x", padx=12, pady=(10, 6))
        ttk.Label(top, text="몬스터 EXP·드랍 / 퀘스트 보상 / 누적 경험치 기댓값 밸런스 통합기", style="Header.TLabel").pack(side="left")
        ttk.Button(top, text="전체 지역 일괄 자동 밸런싱", style="Accent.TButton", command=self._auto_sync_all).pack(side="right", padx=(6, 0))
        ttk.Button(top, text="새로고침", command=self.reload_all).pack(side="right")

        self.sub_nb = ttk.Notebook(self)
        self.sub_nb.pack(fill="both", expand=True, padx=12, pady=(0, 10))

        # ==============================================================
        # SUB-TAB 1: REGIONS + MONSTER EXP / GOLD / DROP TABLE
        # ==============================================================
        t1 = ttk.Frame(self.sub_nb)
        self.sub_nb.add(t1, text="  1. 지역·몬스터 EXP & 드랍  ")

        body = ttk.PanedWindow(t1, orient="horizontal")
        body.pack(fill="both", expand=True, padx=4, pady=6)

        # Left pane: Regions expected level
        left = ttk.Frame(body)
        body.add(left, weight=2)
        ttk.Label(left, text="지역별 평균 레벨 기대값 (data/maps.json)", style="Header.TLabel").pack(anchor="w", pady=(0, 4))
        self.reg_tree = ttk.Treeview(left, columns=("map_id", "name", "exp_lv", "avg_lv"), show="headings", height=16)
        for col, title, w in [("map_id", "맵 ID", 125), ("name", "지역명", 145), ("exp_lv", "기대 Lv", 60), ("avg_lv", "몹 평균", 64)]:
            self.reg_tree.heading(col, text=title)
            self.reg_tree.column(col, width=w, anchor="center" if col in ("exp_lv", "avg_lv") else "w")
        self.reg_tree.pack(fill="both", expand=True)
        self.reg_tree.bind("<<TreeviewSelect>>", self._on_region_select)

        reg_ctl = ttk.Frame(left)
        reg_ctl.pack(fill="x", pady=(8, 0))
        ttk.Label(reg_ctl, text="기대 Lv:").pack(side="left")
        self.reg_lv_var = tk.IntVar(value=5)
        ttk.Spinbox(reg_ctl, from_=1, to=30, textvariable=self.reg_lv_var, width=4).pack(side="left", padx=4)
        self.reg_scale_var = tk.BooleanVar(value=True)
        ttk.Checkbutton(reg_ctl, text="소속 몹 자동보정", variable=self.reg_scale_var).pack(side="left", padx=4)
        ttk.Button(reg_ctl, text="적용", style="Accent.TButton", command=self._apply_region_level).pack(side="right")

        # Right pane: Monster stats + EXP/Gold + Drop table editor
        right = ttk.Frame(body)
        body.add(right, weight=4)
        ttk.Label(right, text="몬스터 스펙 · 사냥 EXP/골드 · 드랍 아이템 (data/monsters.json)", style="Header.TLabel").pack(anchor="w", pady=(0, 4))
        cols = ("id", "name", "lv", "arch", "hp", "atk", "exp", "gold", "drops")
        self.mon_tree = ttk.Treeview(right, columns=cols, show="headings", height=11)
        specs = [
            ("id", "ID", 125), ("name", "이름", 105), ("lv", "Lv", 34), ("arch", "특색", 66),
            ("hp", "HP", 48), ("atk", "ATK", 42), ("exp", "EXP", 52), ("gold", "골드", 48),
            ("drops", "사냥 드랍 아이템", 185),
        ]
        for col, title, w in specs:
            self.mon_tree.heading(col, text=title)
            self.mon_tree.column(col, width=w, anchor="w" if col in ("id", "name", "drops") else "center")
        self.mon_tree.pack(fill="both", expand=True)
        self.mon_tree.bind("<<TreeviewSelect>>", self._on_monster_select)

        mon_ctl = ttk.Frame(right)
        mon_ctl.pack(fill="x", pady=(6, 4))
        ttk.Label(mon_ctl, text="Lv:").pack(side="left")
        self.mon_lv_var = tk.IntVar(value=5)
        ttk.Spinbox(mon_ctl, from_=1, to=30, textvariable=self.mon_lv_var, width=4).pack(side="left", padx=(2, 6))
        ttk.Label(mon_ctl, text="특색:").pack(side="left")
        self.mon_arch_var = tk.StringVar(value="balanced")
        ttk.Combobox(
            mon_ctl, textvariable=self.mon_arch_var,
            values=list(self.core.MONSTER_ARCHETYPES.keys()), state="readonly", width=9
        ).pack(side="left", padx=(2, 6))
        ttk.Label(mon_ctl, text="EXP:").pack(side="left")
        self.mon_exp_var = tk.StringVar(value="30")
        ttk.Entry(mon_ctl, textvariable=self.mon_exp_var, width=6).pack(side="left", padx=(2, 6))
        ttk.Label(mon_ctl, text="골드:").pack(side="left")
        self.mon_gold_var = tk.StringVar(value="20")
        ttk.Entry(mon_ctl, textvariable=self.mon_gold_var, width=6).pack(side="left", padx=(2, 6))
        self.mon_recompute_var = tk.BooleanVar(value=False)
        ttk.Checkbutton(mon_ctl, text="레벨/특색 스펙 재계산", variable=self.mon_recompute_var).pack(side="left", padx=4)
        ttk.Button(mon_ctl, text="몬스터 적용", style="Accent.TButton", command=self._apply_monster_balance).pack(side="right")

        # Monster drop-table editor frame
        dbox = ttk.LabelFrame(right, text="선택 몬스터 드랍 아이템 설정 (drop_table)", padding=6)
        dbox.pack(fill="x", pady=(2, 0))
        self.drop_listbox = tk.Listbox(
            dbox, height=3, bg=BG_INPUT, fg=FG_TEXT, selectbackground=ACCENT,
            selectforeground="#111111", bd=0, highlightthickness=1, highlightbackground=BG_PANEL,
            exportselection=False,
        )
        self.drop_listbox.pack(fill="x", pady=(0, 4))
        dctl = ttk.Frame(dbox)
        dctl.pack(fill="x")
        ttk.Label(dctl, text="아이템:").pack(side="left")
        self.v_drop_item = tk.StringVar()
        self.cb_drop_item = ttk.Combobox(dctl, textvariable=self.v_drop_item, state="readonly", width=22)
        self.cb_drop_item.pack(side="left", padx=4)
        ttk.Label(dctl, text="확률(0~1):").pack(side="left")
        self.v_drop_chance = tk.StringVar(value="0.25")
        ttk.Entry(dctl, textvariable=self.v_drop_chance, width=5).pack(side="left", padx=3)
        ttk.Label(dctl, text="수량:").pack(side="left")
        self.v_drop_min = tk.StringVar(value="1")
        self.v_drop_max = tk.StringVar(value="1")
        ttk.Entry(dctl, textvariable=self.v_drop_min, width=3).pack(side="left", padx=2)
        ttk.Label(dctl, text="~").pack(side="left")
        ttk.Entry(dctl, textvariable=self.v_drop_max, width=3).pack(side="left", padx=2)
        ttk.Button(dctl, text="+ 드랍 추가/수정", command=self._add_monster_drop).pack(side="left", padx=4)
        ttk.Button(dctl, text="- 선택 삭제", command=self._remove_monster_drop).pack(side="right")

        # ==============================================================
        # SUB-TAB 2: UNIFORM QUEST REWARD CONTROLLER
        # ==============================================================
        t2 = ttk.Frame(self.sub_nb)
        self.sub_nb.add(t2, text="  2. 퀘스트 보상 일괄 관리  ")

        qtop = ttk.Frame(t2, padding=(4, 6))
        qtop.pack(fill="x")
        ttk.Label(qtop, text="맵 필터:").pack(side="left")
        self.v_q_map = tk.StringVar(value="all")
        self.cb_q_map = ttk.Combobox(qtop, textvariable=self.v_q_map, state="readonly", width=16)
        self.cb_q_map.pack(side="left", padx=(4, 10))
        self.cb_q_map.bind("<<ComboboxSelected>>", lambda _e: self._reload_quests())

        ttk.Label(qtop, text="구분:").pack(side="left")
        self.v_q_kind = tk.StringVar(value="all")
        cb_qk = ttk.Combobox(qtop, textvariable=self.v_q_kind, values=["all", "main", "sub"], state="readonly", width=7)
        cb_qk.pack(side="left", padx=(4, 14))
        cb_qk.bind("<<ComboboxSelected>>", lambda _e: self._reload_quests())

        ttk.Label(qtop, text="일괄 배율 — EXP x").pack(side="left")
        self.v_q_exp_mult = tk.StringVar(value="1.0")
        ttk.Entry(qtop, textvariable=self.v_q_exp_mult, width=5).pack(side="left", padx=3)
        ttk.Label(qtop, text="골드 x").pack(side="left")
        self.v_q_gold_mult = tk.StringVar(value="1.0")
        ttk.Entry(qtop, textvariable=self.v_q_gold_mult, width=5).pack(side="left", padx=3)
        ttk.Button(qtop, text="현재 필터 퀘스트 일괄 배율 적용", style="Accent.TButton", command=self._batch_scale_quests).pack(side="right")

        qcols = ("id", "kind", "map", "title", "exp", "gold", "item")
        self.quest_tree = ttk.Treeview(t2, columns=qcols, show="headings", height=15)
        for col, title, w in [
            ("id", "퀘스트 ID", 170), ("kind", "구분", 56), ("map", "소속 맵", 125),
            ("title", "제목", 220), ("exp", "EXP 보상", 74), ("gold", "골드 보상", 74), ("item", "보상 아이템", 145),
        ]:
            self.quest_tree.heading(col, text=title)
            self.quest_tree.column(col, width=w, anchor="w" if col in ("id", "map", "title", "item") else "center")
        self.quest_tree.pack(fill="both", expand=True, padx=4, pady=4)
        self.quest_tree.bind("<<TreeviewSelect>>", self._on_quest_select)

        qctl = ttk.Frame(t2, padding=(4, 6))
        qctl.pack(fill="x")
        ttk.Label(qctl, text="선택 퀘스트 EXP:").pack(side="left")
        self.v_qe_exp = tk.StringVar(value="0")
        ttk.Entry(qctl, textvariable=self.v_qe_exp, width=7).pack(side="left", padx=(4, 10))
        ttk.Label(qctl, text="골드:").pack(side="left")
        self.v_qe_gold = tk.StringVar(value="0")
        ttk.Entry(qctl, textvariable=self.v_qe_gold, width=7).pack(side="left", padx=(4, 10))
        ttk.Label(qctl, text="보상 아이템:").pack(side="left")
        self.v_qe_item = tk.StringVar()
        self.cb_qe_item = ttk.Combobox(qctl, textvariable=self.v_qe_item, state="readonly", width=24)
        self.cb_qe_item.pack(side="left", padx=(4, 10))
        ttk.Button(qctl, text="선택 퀘스트 보상 저장", style="Accent.TButton", command=self._save_selected_quest).pack(side="right")

        # ==============================================================
        # SUB-TAB 3: CUMULATIVE EXPECTED EXP & LEVEL PROGRESSION SIMULATOR
        # ==============================================================
        t3 = ttk.Frame(self.sub_nb)
        self.sub_nb.add(t3, text="  3. 누적 경험치 기댓값 시뮬레이터  ")

        stop = ttk.Frame(t3, padding=(4, 6))
        stop.pack(fill="x")
        ttk.Label(stop, text="기본 맵당 사냥 수 (n_i):").pack(side="left")
        self.v_sim_default_n = tk.IntVar(value=8)
        ttk.Spinbox(stop, from_=0, to=200, textvariable=self.v_sim_default_n, width=5, command=self._reload_exp_simulator).pack(side="left", padx=(4, 12))
        self.v_sim_include_boss = tk.BooleanVar(value=True)
        ttk.Checkbutton(stop, text="보스 처치 EXP 포함", variable=self.v_sim_include_boss, command=self._reload_exp_simulator).pack(side="left", padx=(0, 14))

        ttk.Label(stop, text="선택 맵 개별 n_i:").pack(side="left")
        self.v_sim_map_n = tk.IntVar(value=8)
        ttk.Spinbox(stop, from_=0, to=500, textvariable=self.v_sim_map_n, width=5).pack(side="left", padx=4)
        ttk.Button(stop, text="이 맵 n_i 적용", command=self._apply_map_kills_override).pack(side="left", padx=4)
        ttk.Button(stop, text="n_i 초기화", command=self._reset_kills_overrides).pack(side="left", padx=4)
        ttk.Button(stop, text="기댓값 재계산", style="Accent.TButton", command=self._reload_exp_simulator).pack(side="right")

        scols = ("idx", "map", "name", "exp_lv", "ni", "avg_m", "main_q", "sub_q", "mon_e", "lv_main", "lv_all", "delta", "status")
        self.sim_tree = ttk.Treeview(t3, columns=scols, show="headings", height=13)
        for col, title, w in [
            ("idx", "#", 30), ("map", "맵 ID", 118), ("name", "지역명", 130), ("exp_lv", "기대Lv", 52),
            ("ni", "n_i", 40), ("avg_m", "평균몹EXP", 68), ("main_q", "메인Q EXP", 72), ("sub_q", "서브Q EXP", 72),
            ("mon_e", "사냥 EXP", 68), ("lv_main", "메인만 Lv", 72), ("lv_all", "전체 Lv", 68),
            ("delta", "편차", 48), ("status", "판정", 56),
        ]:
            self.sim_tree.heading(col, text=title)
            self.sim_tree.column(col, width=w, anchor="w" if col in ("map", "name") else "center")
        self.sim_tree.pack(fill="both", expand=True, padx=4, pady=4)
        self.sim_tree.bind("<<TreeviewSelect>>", self._on_sim_select)

        self.lbl_sim_detail = ttk.Label(
            t3,
            text="공식: 누적 EXP(k) = Σ(메인 퀘스트 EXP + 서브 퀘스트 EXP + n_i × 맵 평균 몬스터 EXP) | 레벨업 필요 EXP = Lv × 100",
            style="Muted.TLabel",
        )
        self.lbl_sim_detail.pack(anchor="w", padx=6, pady=(2, 4))

    def reload_all(self) -> None:
        items_raw = self.core._read_json("data/items.json").get("items", [])
        self._item_choices = [("", "(없음)")] + [(it["id"], f"{it['id']} — {it.get('name', it['id'])}") for it in items_raw]
        self.cb_drop_item.configure(values=[lbl for _, lbl in self._item_choices[1:]])
        if self._item_choices[1:] and not self.v_drop_item.get():
            self.v_drop_item.set(self._item_choices[1][1])
        self.cb_qe_item.configure(values=[lbl for _, lbl in self._item_choices])

        summary = self.core.get_balance_summary()
        map_ids = ["all"] + [r["map_id"] for r in summary["regions"]]
        self.cb_q_map.configure(values=map_ids)

        for item in self.reg_tree.get_children():
            self.reg_tree.delete(item)
        for r in summary["regions"]:
            self.reg_tree.insert("", "end", iid=r["map_id"], values=(r["map_id"], r["name"], r["expected_level"], r["avg_monster_level"]))

        self._mon_by_id = {m["id"]: m for m in summary["monsters"]}
        prev_m = self.mon_tree.selection()[0] if self.mon_tree.selection() else None
        for item in self.mon_tree.get_children():
            self.mon_tree.delete(item)
        for m in summary["monsters"]:
            self.mon_tree.insert(
                "", "end", iid=m["id"],
                values=(m["id"], m["name"], m["level"], m["archetype"], m["max_hp"], m["atk"],
                        m["exp_reward"], m["gold_reward"], m["drop_summary"]),
            )
        if prev_m and self.mon_tree.exists(prev_m):
            self.mon_tree.selection_set(prev_m)
            self._on_monster_select()

        self._reload_quests()
        self._reload_exp_simulator()

    def _on_region_select(self, _evt=None) -> None:
        sel = self.reg_tree.selection()
        if not sel:
            return
        vals = self.reg_tree.item(sel[0], "values")
        self.reg_lv_var.set(int(vals[2]))

    def _on_monster_select(self, _evt=None) -> None:
        sel = self.mon_tree.selection()
        if not sel:
            return
        m = self._mon_by_id.get(sel[0])
        if not m:
            return
        self.mon_lv_var.set(int(m["level"]))
        self.mon_arch_var.set(str(m["archetype"]))
        self.mon_exp_var.set(str(m["exp_reward"]))
        self.mon_gold_var.set(str(m["gold_reward"]))
        self.drop_listbox.delete(0, "end")
        for d in m.get("drop_table", []):
            pct = int(round(float(d.get("chance", 0.0)) * 100))
            self.drop_listbox.insert(
                "end", f"{d['item_id']} | 확률 {pct}% | 수량 {d.get('min_count', 1)}~{d.get('max_count', 1)}"
            )

    def _apply_region_level(self) -> None:
        sel = self.reg_tree.selection()
        if not sel:
            return
        map_id = sel[0]
        try:
            res = self.core.set_region_expected_level(map_id, self.reg_lv_var.get(), auto_scale_monsters=self.reg_scale_var.get())
            self.reload_all()
            self.app.set_status(f"[{map_id}] 기대 레벨 Lv.{res['expected_level']} 적용 ({len(res['scaled_monsters'])}종 몬스터 보정)")
        except Exception as ex:
            messagebox.showerror("지역 밸런스 오류", str(ex))

    def _apply_monster_balance(self) -> None:
        sel = self.mon_tree.selection()
        if not sel:
            return
        mon_id = sel[0]
        try:
            recomp = self.mon_recompute_var.get()
            res = self.core.set_monster_balance(
                mon_id,
                level=self.mon_lv_var.get() if recomp else None,
                archetype=self.mon_arch_var.get() if recomp else None,
                exp_reward=int(self.mon_exp_var.get()),
                gold_reward=int(self.mon_gold_var.get()),
                recompute_stats=recomp,
            )
            self.reload_all()
            st = res["stats"]
            self.app.set_status(f"[{mon_id}] Lv.{st['level']} {st['archetype']} EXP={st['exp_reward']} GOLD={st['gold_reward']} 저장 완료")
        except Exception as ex:
            messagebox.showerror("몬스터 밸런스 오류", str(ex))

    def _parse_choice_id(self, label: str) -> str:
        for cid, lbl in self._item_choices:
            if lbl == label:
                return cid
        return ""

    def _add_monster_drop(self) -> None:
        sel = self.mon_tree.selection()
        if not sel:
            messagebox.showwarning("선택 필요", "먼저 몬스터를 선택하세요.")
            return
        mon_id = sel[0]
        iid = self._parse_choice_id(self.v_drop_item.get())
        if not iid:
            messagebox.showwarning("아이템 필요", "드랍할 아이템을 선택하세요.")
            return
        try:
            self.core.add_monster_drop(
                mon_id, iid, float(self.v_drop_chance.get()),
                int(self.v_drop_min.get()), int(self.v_drop_max.get()),
            )
            self.reload_all()
            self.app.set_status(f"[{mon_id}] 드랍 아이템 '{iid}' 저장 완료")
        except Exception as ex:
            messagebox.showerror("드랍 저장 오류", str(ex))

    def _remove_monster_drop(self) -> None:
        sel = self.mon_tree.selection()
        dsel = self.drop_listbox.curselection()
        if not sel or not dsel:
            return
        mon_id = sel[0]
        line = self.drop_listbox.get(dsel[0])
        iid = line.split("|")[0].strip()
        try:
            self.core.remove_monster_drop(mon_id, iid)
            self.reload_all()
            self.app.set_status(f"[{mon_id}] 드랍 아이템 '{iid}' 제거 완료")
        except Exception as ex:
            messagebox.showerror("드랍 삭제 오류", str(ex))

    def _reload_quests(self) -> None:
        rows = self.core.list_quest_rewards(map_id=self.v_q_map.get(), kind=self.v_q_kind.get())
        prev_q = self.quest_tree.selection()[0] if self.quest_tree.selection() else None
        for item in self.quest_tree.get_children():
            self.quest_tree.delete(item)
        for q in rows:
            item_lbl = f"{q['reward_item_name']} ({q['reward_item_id']})" if q["reward_item_id"] else "-"
            self.quest_tree.insert(
                "", "end", iid=q["id"],
                values=(q["id"], "메인" if q["kind"] == "main" else "서브", q["map_id"],
                        q["title"], q["exp_reward"], q["gold_reward"], item_lbl),
            )
        if prev_q and self.quest_tree.exists(prev_q):
            self.quest_tree.selection_set(prev_q)
            self._on_quest_select()

    def _on_quest_select(self, _evt=None) -> None:
        sel = self.quest_tree.selection()
        if not sel:
            return
        qid = sel[0]
        q = next((x for x in self.core.list_quest_rewards() if x["id"] == qid), None)
        if not q:
            return
        self.v_qe_exp.set(str(q["exp_reward"]))
        self.v_qe_gold.set(str(q["gold_reward"]))
        rid = q.get("reward_item_id", "")
        lbl = next((l for cid, l in self._item_choices if cid == rid), "(없음)")
        self.v_qe_item.set(lbl)

    def _save_selected_quest(self) -> None:
        sel = self.quest_tree.selection()
        if not sel:
            return
        qid = sel[0]
        try:
            res = self.core.set_quest_reward(
                qid,
                exp_reward=int(self.v_qe_exp.get()),
                gold_reward=int(self.v_qe_gold.get()),
                reward_item_id=self._parse_choice_id(self.v_qe_item.get()),
            )
            self._reload_quests()
            self._reload_exp_simulator()
            self.app.set_status(f"[퀘스트 보상 저장] {qid} -> EXP {res['exp_reward']}, 골드 {res['gold_reward']}")
        except Exception as ex:
            messagebox.showerror("퀘스트 보상 오류", str(ex))

    def _batch_scale_quests(self) -> None:
        try:
            em = float(self.v_q_exp_mult.get())
            gm = float(self.v_q_gold_mult.get())
            res = self.core.batch_scale_quest_rewards(
                exp_mult=em, gold_mult=gm, map_id=self.v_q_map.get(), kind=self.v_q_kind.get(), round_to=5
            )
            self._reload_quests()
            self._reload_exp_simulator()
            self.app.set_status(f"[퀘스트 일괄 배율] {res['updated_count']}개 퀘스트 조정 완료 (EXP x{em}, 골드 x{gm})")
        except Exception as ex:
            messagebox.showerror("퀘스트 일괄 조정 오류", str(ex))

    def _reload_exp_simulator(self) -> None:
        sim = self.core.simulate_exp_progression(
            kills_per_map=self._kills_overrides,
            default_kills=self.v_sim_default_n.get(),
            include_boss_exp=self.v_sim_include_boss.get(),
        )
        self._sim_stages_by_map = {s["map_id"]: s for s in sim["stages"]}
        prev_s = self.sim_tree.selection()[0] if self.sim_tree.selection() else None
        for item in self.sim_tree.get_children():
            self.sim_tree.delete(item)
        for s in sim["stages"]:
            d = s["delta_vs_expected_all"]
            d_str = f"+{d}" if d > 0 else str(d)
            self.sim_tree.insert(
                "", "end", iid=s["map_id"],
                values=(
                    s["stage_index"], s["map_id"], s["map_name"], f"Lv.{s['expected_level']}",
                    s["kills_n"], f"{s['avg_monster_exp']:.0f}", s["main_quest_exp"], s["sub_quest_exp"],
                    s["monster_exp"], f"Lv.{s['sim_exact_main_only']:.1f}", f"Lv.{s['sim_exact_all']:.1f}",
                    d_str, s["pacing_status"],
                ),
            )
        if prev_s and self.sim_tree.exists(prev_s):
            self.sim_tree.selection_set(prev_s)
            self._on_sim_select()

    def _on_sim_select(self, _evt=None) -> None:
        sel = self.sim_tree.selection()
        if not sel:
            return
        s = self._sim_stages_by_map.get(sel[0])
        if not s:
            return
        self.v_sim_map_n.set(int(s["kills_n"]))
        mons = ", ".join(f"{m['name']}({m['exp_reward']}EXP×{m['spawn_count']})" for m in s["native_monsters"]) or "몬스터 없음"
        self.lbl_sim_detail.configure(
            text=f"[{s['map_id']}] 누적 EXP(메인+몹)={s['cum_exp_main_only']:,} -> Lv.{s['sim_exact_main_only']:.2f} | "
                 f"누적 EXP(메인+서브+몹)={s['cum_exp_all']:,} -> Lv.{s['sim_exact_all']:.2f} | 출몰: {mons}"
        )

    def _apply_map_kills_override(self) -> None:
        sel = self.sim_tree.selection()
        if not sel:
            return
        self._kills_overrides[sel[0]] = max(0, int(self.v_sim_map_n.get()))
        self._reload_exp_simulator()

    def _reset_kills_overrides(self) -> None:
        self._kills_overrides.clear()
        self._reload_exp_simulator()

    def _auto_sync_all(self) -> None:
        try:
            res = self.core.auto_balance_all_regions()
            self.reload_all()
            self.app.set_status(f"전체 {res['regions_updated']}개 지역 / {res['monsters_updated']}종 몬스터 일괄 밸런싱 완료!")
            messagebox.showinfo("일괄 밸런싱 완료", f"전체 {res['regions_updated']}개 지역 기대 레벨 및 {res['monsters_updated']}종 몬스터 스펙이 동기화되었습니다.")
        except Exception as ex:
            messagebox.showerror("일괄 밸런싱 오류", str(ex))


# ======================================================================
# TAB 11: AUDIO / BGM RESOURCE MANAGER (오디오·BGM 리소스 관리)
# ======================================================================
class AudioResourceTab(ttk.Frame):
    def __init__(self, parent, app: DesignerApp):
        super().__init__(parent)
        self.app = app
        self.core = app.core
        self._selected_id: Optional[str] = None
        self._selected_rule_id: Optional[str] = None
        self._selected_req_id: Optional[str] = None
        self._candidate_ids: List[str] = []
        self._rule_track_choices: List[Tuple[str, str]] = []
        self._missing_bgm_templates: List[Dict[str, Any]] = []
        self._build_ui()
        self.reload_all()

    def _build_ui(self) -> None:
        top = ttk.Frame(self, padding=(10, 8))
        top.pack(fill="x")
        ttk.Label(top, text="오디오·BGM 리소스 & 상태별 동적 분기 관리 (data/audio.json)", style="Header.TLabel").pack(side="left")

        ttk.Button(top, text="새로고침", command=self.reload_all).pack(side="right", padx=3)
        ttk.Button(top, text="무결성 검사", command=self._verify_audio).pack(side="right", padx=3)
        ttk.Button(top, text="미등록 파일 스캔", command=self._scan_unregistered).pack(side="right", padx=3)
        ttk.Button(top, text="+ 신규 음원 업로드", style="Accent.TButton", command=self._upload_dialog).pack(side="right", padx=3)

        self.sub_nb = ttk.Notebook(self)
        self.sub_nb.pack(fill="both", expand=True, padx=10, pady=(0, 10))

        # --- SUB-TAB 1: TRACK LIBRARY ---
        tab_tracks = ttk.Frame(self.sub_nb)
        self.sub_nb.add(tab_tracks, text="  1. 음원 라이브러리 (tracks)  ")

        tbar = ttk.Frame(tab_tracks, padding=(6, 6))
        tbar.pack(fill="x")
        ttk.Label(tbar, text="분류:").pack(side="left", padx=(0, 4))
        self.filter_cat_var = tk.StringVar(value="all")
        cb_cat = ttk.Combobox(
            tbar, textvariable=self.filter_cat_var,
            values=["all"] + list(AUDIO_CATEGORIES.keys()), state="readonly", width=9
        )
        cb_cat.pack(side="left")
        cb_cat.bind("<<ComboboxSelected>>", lambda _e: self.reload_all())

        ttk.Label(tbar, text="타겟:").pack(side="left", padx=(10, 4))
        self.filter_tgt_var = tk.StringVar(value="all")
        cb_tgt = ttk.Combobox(
            tbar, textvariable=self.filter_tgt_var,
            values=["all"] + list(AUDIO_TARGET_TYPES.keys()), state="readonly", width=11
        )
        cb_tgt.pack(side="left")
        cb_tgt.bind("<<ComboboxSelected>>", lambda _e: self.reload_all())

        body = ttk.PanedWindow(tab_tracks, orient="horizontal")
        body.pack(fill="both", expand=True, padx=4, pady=(0, 4))

        # Left pane: registered audio list
        left = ttk.Frame(body)
        body.add(left, weight=3)
        cols = ("id", "cat", "kname", "fname", "target", "size", "ok")
        self.tree = ttk.Treeview(left, columns=cols, show="headings", height=18)
        col_specs = [
            ("id", "트랙 ID", 145),
            ("cat", "분류", 56),
            ("kname", "한글 곡명", 160),
            ("fname", "저장 영문 파일명", 175),
            ("target", "BGM 타겟", 165),
            ("size", "용량", 62),
            ("ok", "파일", 48),
        ]
        for c, title, w in col_specs:
            self.tree.heading(c, text=title)
            self.tree.column(c, width=w, anchor="w" if c in ("id", "kname", "fname", "target") else "center")
        self.tree.pack(fill="both", expand=True)
        self.tree.bind("<<TreeviewSelect>>", self._on_select)

        # Right pane: detail metadata editor
        right = ttk.Frame(body, padding=(12, 4))
        body.add(right, weight=2)
        ttk.Label(right, text="선택 음원 메타데이터 편집", style="Header.TLabel").pack(anchor="w", pady=(0, 6))

        form = ttk.Frame(right)
        form.pack(fill="x")
        form.columnconfigure(1, weight=1)

        self.v_id = tk.StringVar()
        self.v_cat = tk.StringVar(value="bgm")
        self.v_kname = tk.StringVar()
        self.v_fname = tk.StringVar()
        self.v_rename = tk.BooleanVar(value=True)
        self.v_path = tk.StringVar()
        self.v_vol = tk.StringVar(value="0.8")
        self.v_loop = tk.BooleanVar(value=True)
        self.v_target_type = tk.StringVar(value="unassigned")
        self.v_target_ids = tk.StringVar()

        rows = [
            ("트랙 ID:", self.v_id, "readonly"),
            ("카테고리:", self.v_cat, "cat"),
            ("한글 곡명:", self.v_kname, "entry"),
            ("영문 파일명:", self.v_fname, "entry"),
            ("저장 경로:", self.v_path, "readonly"),
            ("기본 볼륨(0~1):", self.v_vol, "entry"),
        ]
        for r, (lbl, var, kind) in enumerate(rows):
            ttk.Label(form, text=lbl).grid(row=r, column=0, sticky="w", pady=3, padx=(0, 6))
            if kind == "readonly":
                ttk.Entry(form, textvariable=var, state="readonly").grid(row=r, column=1, sticky="ew", pady=3)
            elif kind == "cat":
                ttk.Combobox(form, textvariable=var, values=list(AUDIO_CATEGORIES.keys()), state="readonly").grid(row=r, column=1, sticky="ew", pady=3)
            else:
                ttk.Entry(form, textvariable=var).grid(row=r, column=1, sticky="ew", pady=3)

        opts = ttk.Frame(right)
        opts.pack(fill="x", pady=(4, 6))
        ttk.Checkbutton(opts, text="파일명/분류 변경 시 실제 파일도 이동·이름변경", variable=self.v_rename).pack(side="left")
        ttk.Checkbutton(opts, text="루프 재생", variable=self.v_loop).pack(side="right")

        # BGM target selector block
        tbox = ttk.LabelFrame(right, text="BGM 타겟 설정 (맵 / 게임 상태 / 보스 등)", padding=8)
        tbox.pack(fill="x", pady=(4, 6))

        trow = ttk.Frame(tbox)
        trow.pack(fill="x", pady=(0, 4))
        ttk.Label(trow, text="타겟 유형:").pack(side="left")
        cb_tt = ttk.Combobox(
            trow, textvariable=self.v_target_type,
            values=list(AUDIO_TARGET_TYPES.keys()), state="readonly", width=14
        )
        cb_tt.pack(side="left", padx=6)
        cb_tt.bind("<<ComboboxSelected>>", lambda _e: self._refresh_target_candidates())
        self.lbl_tt_desc = ttk.Label(trow, text="", style="Muted.TLabel")
        self.lbl_tt_desc.pack(side="left", padx=4)

        self.target_listbox = tk.Listbox(
            tbox, selectmode="multiple", height=5, bg=BG_INPUT, fg=FG_TEXT,
            selectbackground=ACCENT, selectforeground="#111111", bd=0,
            highlightthickness=1, highlightbackground=BG_PANEL, exportselection=False,
        )
        self.target_listbox.pack(fill="x", pady=(0, 4))
        self.target_listbox.bind("<<ListboxSelect>>", self._on_target_listbox_select)

        tid_row = ttk.Frame(tbox)
        tid_row.pack(fill="x")
        ttk.Label(tid_row, text="타겟 ID(쉼표 구분):").pack(side="left")
        ttk.Entry(tid_row, textvariable=self.v_target_ids).pack(side="left", fill="x", expand=True, padx=(6, 0))

        # Reference description block
        ttk.Label(right, text="참고용 설명 (분위기·추천 용도 메모):").pack(anchor="w", pady=(4, 2))
        self.txt_desc = tk.Text(
            right, height=4, bg=BG_INPUT, fg=FG_TEXT, insertbackground=FG_TEXT,
            wrap="word", bd=0, highlightthickness=1, highlightbackground=BG_PANEL,
            font=("Malgun Gothic", 9),
        )
        self.txt_desc.pack(fill="both", expand=True, pady=(0, 8))

        btns = ttk.Frame(right)
        btns.pack(fill="x")
        ttk.Button(btns, text="메타데이터 저장", style="Accent.TButton", command=self._save_selected).pack(side="left", fill="x", expand=True, padx=(0, 4))
        ttk.Button(btns, text="등록 삭제", command=self._delete_selected).pack(side="right")

        # --- SUB-TAB 2: DYNAMIC STATE BGM ROUTING RULES ---
        tab_rules = ttk.Frame(self.sub_nb)
        self.sub_nb.add(tab_rules, text="  2. 상태별 BGM 분기 규칙 (routing)  ")

        rtop = ttk.Frame(tab_rules, padding=(6, 6))
        rtop.pack(fill="x")
        ttk.Label(
            rtop,
            text="우선순위 순으로 상태(추포령·포졸 추격·포두 대장 전파·맵 기본)에 재생할 BGM을 교체합니다. (전환 0.0초 = 무지연 즉시 전환 · 인게임 F11 실시간 반영)",
            style="Muted.TLabel",
        ).pack(side="left")
        ttk.Button(rtop, text="+ 새 상태 규칙", command=self._new_rule_dialog).pack(side="right", padx=3)

        rbody = ttk.PanedWindow(tab_rules, orient="horizontal")
        rbody.pack(fill="both", expand=True, padx=4, pady=(0, 4))

        rleft = ttk.Frame(rbody)
        rbody.add(rleft, weight=3)
        rcols = ("prio", "id", "label", "cond", "maps", "track", "trans", "en")
        self.rule_tree = ttk.Treeview(rleft, columns=rcols, show="headings", height=18)
        rspecs = [
            ("prio", "우선", 44),
            ("id", "규칙 ID", 140),
            ("label", "상태 이름", 165),
            ("cond", "분기 조건", 105),
            ("maps", "적용 맵", 115),
            ("track", "연결된 BGM", 185),
            ("trans", "전환", 52),
            ("en", "활성", 44),
        ]
        for c, title, w in rspecs:
            self.rule_tree.heading(c, text=title)
            self.rule_tree.column(c, width=w, anchor="w" if c in ("id", "label", "cond", "maps", "track") else "center")
        self.rule_tree.pack(fill="both", expand=True)
        self.rule_tree.bind("<<TreeviewSelect>>", self._on_rule_select)

        rright = ttk.Frame(rbody, padding=(12, 4))
        rbody.add(rright, weight=2)
        ttk.Label(rright, text="선택 상태 BGM 교체 및 분기 편집", style="Header.TLabel").pack(anchor="w", pady=(0, 6))

        rform = ttk.Frame(rright)
        rform.pack(fill="x")
        rform.columnconfigure(1, weight=1)

        self.vr_id = tk.StringVar()
        self.vr_label = tk.StringVar()
        self.vr_prio = tk.StringVar(value="80")
        self.vr_cond = tk.StringVar(value="map_default")
        self.vr_screen = tk.StringVar(value="playing")
        self.vr_maps = tk.StringVar()
        self.vr_flag = tk.StringVar()
        self.vr_monster = tk.StringVar()
        self.vr_track = tk.StringVar()
        self.vr_trans = tk.StringVar(value="0.0")
        self.vr_enabled = tk.BooleanVar(value=True)

        rrows = [
            ("규칙 ID:", self.vr_id, "readonly"),
            ("상태 이름:", self.vr_label, "entry"),
            ("우선순위(높을수록 먼저):", self.vr_prio, "entry"),
            ("분기 조건:", self.vr_cond, "cond"),
            ("적용 화면:", self.vr_screen, "screen"),
            ("적용 맵(쉼표, 빈칸=전체):", self.vr_maps, "entry"),
            ("월드 플래그(예: hanyang_curfew_alert):", self.vr_flag, "entry"),
            ("대상 몬스터/대장 ID:", self.vr_monster, "entry"),
            ("전환 시간(초, 0=즉시):", self.vr_trans, "entry"),
        ]
        for r, (lbl, var, kind) in enumerate(rrows):
            ttk.Label(rform, text=lbl).grid(row=r, column=0, sticky="w", pady=3, padx=(0, 6))
            if kind == "readonly":
                ttk.Entry(rform, textvariable=var, state="readonly").grid(row=r, column=1, sticky="ew", pady=3)
            elif kind == "cond":
                ttk.Combobox(rform, textvariable=var, values=list(AUDIO_ROUTING_CONDITIONS.keys()), state="readonly").grid(row=r, column=1, sticky="ew", pady=3)
            elif kind == "screen":
                ttk.Combobox(rform, textvariable=var, values=list(AUDIO_ROUTING_SCREENS), state="readonly").grid(row=r, column=1, sticky="ew", pady=3)
            else:
                ttk.Entry(rform, textvariable=var).grid(row=r, column=1, sticky="ew", pady=3)

        # Dedicated BGM swap section (reuse existing track OR upload brand-new file and bind immediately)
        sbox = ttk.LabelFrame(rright, text="재생할 BGM 선택 / 교체", padding=8)
        sbox.pack(fill="x", pady=(6, 6))
        self.cb_rule_track = ttk.Combobox(sbox, textvariable=self.vr_track, state="readonly")
        self.cb_rule_track.pack(fill="x", pady=(0, 6))
        sbtns = ttk.Frame(sbox)
        sbtns.pack(fill="x")
        ttk.Checkbutton(sbtns, text="규칙 활성화", variable=self.vr_enabled).pack(side="left")
        ttk.Button(sbtns, text="+ 새 음원 업로드 후 바로 적용", command=self._upload_and_assign_to_rule).pack(side="right")

        ttk.Label(rright, text="분기 설명 메모:").pack(anchor="w", pady=(2, 2))
        self.txt_rule_desc = tk.Text(
            rright, height=3, bg=BG_INPUT, fg=FG_TEXT, insertbackground=FG_TEXT,
            wrap="word", bd=0, highlightthickness=1, highlightbackground=BG_PANEL,
            font=("Malgun Gothic", 9),
        )
        self.txt_rule_desc.pack(fill="both", expand=True, pady=(0, 8))

        rbtns = ttk.Frame(rright)
        rbtns.pack(fill="x")
        ttk.Button(rbtns, text="상태 BGM 규칙 저장", style="Accent.TButton", command=self._save_selected_rule).pack(side="left", fill="x", expand=True, padx=(0, 4))
        ttk.Button(rbtns, text="규칙 삭제", command=self._delete_selected_rule).pack(side="right")

        # --- SUB-TAB 3: GAMEAUDIOFORGE REQUEST CONTRACT BUILDER & INBOX ---
        tab_gaf = ttk.Frame(self.sub_nb)
        self.sub_nb.add(tab_gaf, text="  3. GameAudioForge 계약·요청서 & 수신함 (gaf_batch_v1)  ")

        # Top bar: Bridge peer folder + model ID + Export actions
        gtop1 = ttk.Frame(tab_gaf, padding=(6, 6, 6, 2))
        gtop1.pack(fill="x")
        ttk.Label(gtop1, text="GameAudioForge 수신 폴더:").pack(side="left", padx=(0, 4))
        self.vg_peer_dir = tk.StringVar()
        ttk.Entry(gtop1, textvariable=self.vg_peer_dir, width=42).pack(side="left", fill="x", expand=True, padx=(0, 4))
        ttk.Button(gtop1, text="찾아보기...", command=self._browse_peer_dir).pack(side="left", padx=2)
        ttk.Button(gtop1, text="경로 저장", command=self._save_bridge_config).pack(side="left", padx=(2, 10))
        ttk.Label(gtop1, text="모델:").pack(side="left", padx=(0, 4))
        self.vg_model_id = tk.StringVar(value="stabilityai/stable-audio-open-1.0")
        ttk.Entry(gtop1, textvariable=self.vg_model_id, width=30).pack(side="left")

        gtop2 = ttk.Frame(tab_gaf, padding=(6, 2, 6, 6))
        gtop2.pack(fill="x")
        ttk.Label(gtop2, text="요청 상태:").pack(side="left", padx=(0, 4))
        self.vg_status_filter = tk.StringVar(value="all")
        cb_gs = ttk.Combobox(
            gtop2, textvariable=self.vg_status_filter,
            values=["all", "pending", "sent", "completed"], state="readonly", width=10
        )
        cb_gs.pack(side="left", padx=(0, 8))
        cb_gs.bind("<<ComboboxSelected>>", lambda _e: self._reload_requests_and_inbox())

        ttk.Label(gtop2, text="미배정 BGM 빠른 채우기:").pack(side="left", padx=(4, 4))
        self.vg_missing_pick = tk.StringVar()
        self.cb_missing_bgm = ttk.Combobox(gtop2, textvariable=self.vg_missing_pick, state="readonly", width=28)
        self.cb_missing_bgm.pack(side="left", padx=(0, 4))
        ttk.Button(gtop2, text="템플릿 채우기", command=self._fill_request_from_missing).pack(side="left", padx=(0, 8))

        ttk.Button(gtop2, text="GameAudioForge로 발송", style="Accent.TButton", command=lambda: self._export_gaf_dialog(use_peer=True)).pack(side="right", padx=2)
        ttk.Button(gtop2, text="gaf_batch_v1 저장...", command=lambda: self._export_gaf_dialog(use_peer=False)).pack(side="right", padx=2)
        ttk.Button(gtop2, text="JSON 미리보기", command=self._preview_gaf_json).pack(side="right", padx=2)
        ttk.Button(gtop2, text="계약 컨텍스트 갱신", command=self._export_contract_now).pack(side="right", padx=2)

        gbody = ttk.PanedWindow(tab_gaf, orient="horizontal")
        gbody.pack(fill="both", expand=True, padx=4, pady=(0, 4))

        # Left pane: Top Request Queue + Bottom audio_inbox/ Receiver
        gleft = ttk.PanedWindow(gbody, orient="vertical")
        gbody.add(gleft, weight=3)

        req_box = ttk.LabelFrame(gleft, text="제작 요청 큐 (data/audio_requests.json -> gaf_batch_v1)", padding=4)
        gleft.add(req_box, weight=3)

        qcols = ("req_id", "status", "cat", "id", "name", "dur", "target")
        self.req_tree = ttk.Treeview(req_box, columns=qcols, show="headings", height=11)
        qspecs = [
            ("req_id", "요청 ID", 68),
            ("status", "상태", 72),
            ("cat", "분류", 58),
            ("id", "작업 ID", 150),
            ("name", "한글명", 145),
            ("dur", "길이", 50),
            ("target", "타겟", 130),
        ]
        for c, title, w in qspecs:
            self.req_tree.heading(c, text=title)
            self.req_tree.column(c, width=w, anchor="w" if c in ("id", "name", "target") else "center")
        self.req_tree.pack(fill="both", expand=True)
        self.req_tree.bind("<<TreeviewSelect>>", self._on_req_select)

        inbox_box = ttk.LabelFrame(gleft, text="수신함 (audio_inbox/) — GameAudioForge 납품 결과물(jangbaek_audio_v1) 반입", padding=4)
        gleft.add(inbox_box, weight=2)

        ib_btns = ttk.Frame(inbox_box)
        ib_btns.pack(fill="x", pady=(0, 4))
        ttk.Button(ib_btns, text="수신함 새로고침", command=self._reload_inbox_only).pack(side="left", padx=(0, 4))
        ttk.Button(ib_btns, text="Dry-Run 검증", command=lambda: self._import_inbox_action(dry_run=True)).pack(side="left", padx=2)
        ttk.Button(ib_btns, text="수신함 일괄 반입", style="Accent.TButton", command=lambda: self._import_inbox_action(dry_run=False)).pack(side="left", padx=2)
        ttk.Button(ib_btns, text="임의 폴더 직접 반입...", command=self._import_custom_folder_dialog).pack(side="right", padx=2)
        self.vg_import_overwrite = tk.BooleanVar(value=False)
        ttk.Checkbutton(ib_btns, text="기존 항목 덮어쓰기", variable=self.vg_import_overwrite).pack(side="right", padx=6)

        icols = ("batch", "fmt", "manifest")
        self.inbox_tree = ttk.Treeview(inbox_box, columns=icols, show="headings", height=5)
        for c, title, w in [("batch", "배치명", 130), ("fmt", "감지 포맷", 140), ("manifest", "매니페스트 경로", 360)]:
            self.inbox_tree.heading(c, text=title)
            self.inbox_tree.column(c, width=w, anchor="w")
        self.inbox_tree.pack(fill="both", expand=True)

        # Right pane: Request Contract Editor Form
        gright = ttk.Frame(gbody, padding=(10, 4))
        gbody.add(gright, weight=2)

        ghead = ttk.Frame(gright)
        ghead.pack(fill="x", pady=(0, 4))
        ttk.Label(ghead, text="요청서 항목 편집 (gaf_batch_v1 Job)", style="Header.TLabel").pack(side="left")
        ttk.Button(ghead, text="+ 새 요청 초기화", command=self._reset_req_form).pack(side="right")

        gform = ttk.Frame(gright)
        gform.pack(fill="x")
        gform.columnconfigure(1, weight=1)
        gform.columnconfigure(3, weight=1)

        self.vq_req_id = tk.StringVar(value="(신규)")
        self.vq_status = tk.StringVar(value="pending")
        self.vq_id = tk.StringVar()
        self.vq_name = tk.StringVar()
        self.vq_cat = tk.StringVar(value="bgm")
        self.vq_variant_of = tk.StringVar()
        self.vq_target_type = tk.StringVar(value="map")
        self.vq_target_ids = tk.StringVar()
        self.vq_duration = tk.StringVar(value="30.0")
        self.vq_bpm = tk.StringVar(value="90")
        self.vq_vol = tk.StringVar(value="0.85")
        self.vq_lufs = tk.StringVar(value="-16.0")
        self.vq_seed = tk.StringVar(value="1001")
        self.vq_steps = tk.StringVar(value="100")
        self.vq_cfg = tk.StringVar(value="7.0")
        self.vq_xfade = tk.StringVar(value="1.5")
        self.vq_loop = tk.BooleanVar(value=True)
        self.vq_pmin = tk.StringVar(value="0.94")
        self.vq_pmax = tk.StringVar(value="1.06")
        self.vq_cd = tk.StringVar(value="0.06")
        self.vq_voices = tk.StringVar(value="4")
        self.vq_notes = tk.StringVar()

        ttk.Label(gform, text="요청 ID:").grid(row=0, column=0, sticky="w", pady=2, padx=(0, 4))
        ttk.Entry(gform, textvariable=self.vq_req_id, state="readonly", width=12).grid(row=0, column=1, sticky="ew", pady=2, padx=(0, 8))
        ttk.Label(gform, text="상태:").grid(row=0, column=2, sticky="w", pady=2, padx=(0, 4))
        ttk.Combobox(gform, textvariable=self.vq_status, values=["pending", "sent", "completed"], state="readonly", width=11).grid(row=0, column=3, sticky="ew", pady=2)

        ttk.Label(gform, text="작업 ID(영문):").grid(row=1, column=0, sticky="w", pady=2, padx=(0, 4))
        ttk.Entry(gform, textvariable=self.vq_id).grid(row=1, column=1, sticky="ew", pady=2, padx=(0, 8))
        ttk.Label(gform, text="한글명:").grid(row=1, column=2, sticky="w", pady=2, padx=(0, 4))
        ttk.Entry(gform, textvariable=self.vq_name).grid(row=1, column=3, sticky="ew", pady=2)

        ttk.Label(gform, text="분류:").grid(row=2, column=0, sticky="w", pady=2, padx=(0, 4))
        cb_qcat = ttk.Combobox(gform, textvariable=self.vq_cat, values=["bgm", "sfx", "ui", "ambience"], state="readonly", width=10)
        cb_qcat.grid(row=2, column=1, sticky="ew", pady=2, padx=(0, 8))
        cb_qcat.bind("<<ComboboxSelected>>", self._on_req_category_changed)
        ttk.Label(gform, text="변주 그룹(SFX):").grid(row=2, column=2, sticky="w", pady=2, padx=(0, 4))
        ttk.Entry(gform, textvariable=self.vq_variant_of).grid(row=2, column=3, sticky="ew", pady=2)

        ttk.Label(gform, text="타겟 유형:").grid(row=3, column=0, sticky="w", pady=2, padx=(0, 4))
        ttk.Combobox(gform, textvariable=self.vq_target_type, values=list(AUDIO_TARGET_TYPES.keys()), state="readonly").grid(row=3, column=1, sticky="ew", pady=2, padx=(0, 8))
        ttk.Label(gform, text="타겟 ID(쉼표):").grid(row=3, column=2, sticky="w", pady=2, padx=(0, 4))
        ttk.Entry(gform, textvariable=self.vq_target_ids).grid(row=3, column=3, sticky="ew", pady=2)

        # Compact generation & playback parameter grids
        pbox = ttk.LabelFrame(gright, text="생성 & 재생 파라미터 (BGM / SFX)", padding=6)
        pbox.pack(fill="x", pady=(6, 4))
        for col_i in (1, 3, 5, 7):
            pbox.columnconfigure(col_i, weight=1)

        param_rows = [
            [("길이(s):", self.vq_duration), ("BPM:", self.vq_bpm), ("볼륨:", self.vq_vol), ("LUFS:", self.vq_lufs)],
            [("시드:", self.vq_seed), ("스텝:", self.vq_steps), ("CFG:", self.vq_cfg), ("크로스페이드:", self.vq_xfade)],
            [("피치Min:", self.vq_pmin), ("피치Max:", self.vq_pmax), ("쿨타임(s):", self.vq_cd), ("동시발음:", self.vq_voices)],
        ]
        for r_idx, row_defs in enumerate(param_rows):
            for c_idx, (plbl, pvar) in enumerate(row_defs):
                ttk.Label(pbox, text=plbl).grid(row=r_idx, column=c_idx * 2, sticky="w", pady=2, padx=(0, 2))
                ttk.Entry(pbox, textvariable=pvar, width=7).grid(row=r_idx, column=c_idx * 2 + 1, sticky="ew", pady=2, padx=(0, 6))
        ttk.Checkbutton(pbox, text="루프 재생 (BGM / Ambience)", variable=self.vq_loop).grid(row=3, column=0, columnspan=4, sticky="w", pady=(3, 0))

        ttk.Label(gright, text="영문 생성 프롬프트 (Stable Audio prompt):").pack(anchor="w", pady=(4, 2))
        self.txt_req_prompt = tk.Text(
            gright, height=4, bg=BG_INPUT, fg=FG_TEXT, insertbackground=FG_TEXT,
            wrap="word", bd=0, highlightthickness=1, highlightbackground=BG_PANEL,
            font=("Consolas", 9),
        )
        self.txt_req_prompt.pack(fill="both", expand=True, pady=(0, 4))

        nrow = ttk.Frame(gright)
        nrow.pack(fill="x", pady=(0, 6))
        ttk.Label(nrow, text="기획 메모:").pack(side="left", padx=(0, 6))
        ttk.Entry(nrow, textvariable=self.vq_notes).pack(side="left", fill="x", expand=True)

        qbtns = ttk.Frame(gright)
        qbtns.pack(fill="x")
        ttk.Button(qbtns, text="요청 추가 / 수정 저장", style="Accent.TButton", command=self._save_req_form).pack(side="left", fill="x", expand=True, padx=(0, 4))
        ttk.Button(qbtns, text="선택 요청 삭제", command=self._delete_selected_req).pack(side="right")

    def reload_all(self) -> None:
        cat = self.filter_cat_var.get()
        tgt = self.filter_tgt_var.get()
        rows = self.core.list_audio_resources(category=cat, target_type=tgt)
        prev = self._selected_id
        for item in self.tree.get_children():
            self.tree.delete(item)
        for r in rows:
            sz = f"{r['file_size_mb']:.2f}MB" if r["exists"] else "-"
            st = "OK" if r["exists"] else "누락"
            self.tree.insert(
                "", "end", iid=r["id"],
                values=(r["id"], r["category"], r["korean_name"], r["filename"], r["target_summary"], sz, st),
            )
        if prev and self.tree.exists(prev):
            self.tree.selection_set(prev)
            self._load_track_to_form(prev)
        elif rows:
            first = rows[0]["id"]
            self.tree.selection_set(first)
            self._load_track_to_form(first)
        else:
            self._selected_id = None
            self._refresh_target_candidates()

        self._reload_rules()
        self._reload_requests_and_inbox()

    def _reload_rules(self) -> None:
        all_tracks = self.core.list_audio_resources()
        self._rule_track_choices = [("", "(무음 / 재생 안 함)")] + [
            (t["id"], f"{t['id']} — {t['korean_name']}") for t in all_tracks
        ]
        self.cb_rule_track.configure(values=[lbl for _, lbl in self._rule_track_choices])

        rules = self.core.list_audio_routing_rules()
        prev_r = self._selected_rule_id
        for item in self.rule_tree.get_children():
            self.rule_tree.delete(item)
        for r in rules:
            maps_str = ", ".join(r.get("map_ids") or []) or "(전체)"
            trk_str = f"{r['track_korean_name']} ({r['track_id']})" if r.get("track_id") else "(무음)"
            tr_str = "즉시" if float(r.get("transition_sec", 0.0)) <= 0.01 else f"{float(r['transition_sec']):.2f}s"
            self.rule_tree.insert(
                "", "end", iid=r["id"],
                values=(r.get("priority", 50), r["id"], r.get("label", r["id"]), r.get("condition", ""),
                        maps_str, trk_str, tr_str, "ON" if r.get("enabled", True) else "OFF"),
            )
        if prev_r and self.rule_tree.exists(prev_r):
            self.rule_tree.selection_set(prev_r)
            self._load_rule_to_form(prev_r)
        elif rules:
            first_r = rules[0]["id"]
            self.rule_tree.selection_set(first_r)
            self._load_rule_to_form(first_r)
        else:
            self._selected_rule_id = None

    def _on_rule_select(self, _evt=None) -> None:
        sel = self.rule_tree.selection()
        if not sel:
            return
        self._load_rule_to_form(sel[0])

    def _load_rule_to_form(self, rule_id: str) -> None:
        r = self.core.get_audio_routing_rule(rule_id)
        self._selected_rule_id = r["id"]
        self.vr_id.set(r["id"])
        self.vr_label.set(r.get("label", r["id"]))
        self.vr_prio.set(str(r.get("priority", 50)))
        self.vr_cond.set(r.get("condition", "map_default"))
        self.vr_screen.set(r.get("screen", "playing"))
        self.vr_maps.set(", ".join(r.get("map_ids") or []))
        self.vr_flag.set(r.get("world_flag", ""))
        self.vr_monster.set(r.get("target_monster_id", ""))
        self.vr_trans.set(str(r.get("transition_sec", 0.0)))
        self.vr_enabled.set(bool(r.get("enabled", True)))
        tid = str(r.get("track_id", "") or "")
        match_lbl = next((lbl for cid, lbl in self._rule_track_choices if cid == tid), "(무음 / 재생 안 함)")
        self.vr_track.set(match_lbl)
        self.txt_rule_desc.delete("1.0", "end")
        self.txt_rule_desc.insert("1.0", r.get("description", ""))

    def _selected_rule_track_id(self) -> str:
        cur_lbl = self.vr_track.get()
        for cid, lbl in self._rule_track_choices:
            if lbl == cur_lbl:
                return cid
        return ""

    def _save_selected_rule(self) -> None:
        if not self._selected_rule_id:
            return
        try:
            res = self.core.upsert_audio_routing_rule(
                self._selected_rule_id,
                track_id=self._selected_rule_track_id(),
                label=self.vr_label.get(),
                condition=self.vr_cond.get(),
                priority=int(self.vr_prio.get()),
                screen=self.vr_screen.get(),
                map_ids=self.vr_maps.get(),
                world_flag=self.vr_flag.get(),
                target_monster_id=self.vr_monster.get(),
                transition_sec=float(self.vr_trans.get()),
                enabled=self.vr_enabled.get(),
                description=self.txt_rule_desc.get("1.0", "end").strip(),
            )
            self._reload_rules()
            rl = res["rule"]
            self.app.set_status(f"[BGM 규칙 저장] {rl['id']} -> {rl['track_id'] or '(무음)'} ({rl['track_korean_name']})")
        except Exception as ex:
            messagebox.showerror("BGM 규칙 저장 오류", str(ex))

    def _new_rule_dialog(self) -> None:
        rid = simpledialog.askstring("새 상태 BGM 규칙 ID", "영문 소문자/밑줄 규칙 ID를 입력하세요 (예: hanyang_boss_phase2):", parent=self)
        if not rid:
            return
        lbl = simpledialog.askstring("상태 이름", "기획자용 상태 설명 이름을 입력하세요:", initialvalue=rid, parent=self)
        if not lbl:
            return
        try:
            res = self.core.upsert_audio_routing_rule(
                rid, label=lbl, condition="map_default", priority=60, track_id="", transition_sec=0.0, enabled=True
            )
            self._selected_rule_id = res["rule"]["id"]
            self._reload_rules()
            self.app.set_status(f"[새 BGM 규칙 생성] {res['rule']['id']}")
        except Exception as ex:
            messagebox.showerror("BGM 규칙 생성 오류", str(ex))

    def _delete_selected_rule(self) -> None:
        if not self._selected_rule_id:
            return
        rid = self._selected_rule_id
        if not messagebox.askyesno("BGM 규칙 삭제", f"상태 분기 규칙 '{rid}'를 삭제하시겠습니까?"):
            return
        try:
            self.core.delete_audio_routing_rule(rid)
            self._selected_rule_id = None
            self._reload_rules()
            self.app.set_status(f"[BGM 규칙 삭제] {rid}")
        except Exception as ex:
            messagebox.showerror("BGM 규칙 삭제 오류", str(ex))

    def _upload_and_assign_to_rule(self) -> None:
        if not self._selected_rule_id:
            messagebox.showwarning("선택 필요", "먼저 좌측에서 BGM을 교체할 상태 규칙을 선택하세요.")
            return
        fpath = filedialog.askopenfilename(
            title="이 상태에 바로 적용할 새 오디오 파일 선택 (.ogg, .wav, .mp3, .flac)",
            filetypes=[("Audio Files", "*.ogg *.wav *.mp3 *.flac"), ("All Files", "*.*")],
        )
        if not fpath:
            return
        src = Path(fpath)
        kname = simpledialog.askstring("한글 곡명 입력", "한글 곡명을 입력하세요:", initialvalue=src.stem, parent=self)
        if not kname:
            return
        default_en = src.name if self.core.is_safe_ascii_filename(src.name) else f"bgm_{self._selected_rule_id}{src.suffix.lower()}"
        ename = simpledialog.askstring(
            "저장 영문 파일명 입력",
            "저장할 영문 파일명을 입력하세요 (ASCII 영문/숫자/밑줄만 허용):",
            initialvalue=default_en,
            parent=self,
        )
        if not ename:
            return
        try:
            up = self.core.upload_audio_resource(
                src, category="bgm", korean_name=kname, english_filename=ename,
                target_type="combat" if "chase" in self._selected_rule_id or "alert" in self._selected_rule_id else "map",
                target_ids=self.vr_maps.get(),
                description=f"상태 규칙 '{self._selected_rule_id}' 전용 업로드 BGM",
                overwrite=False,
            )
            new_tid = up["track"]["id"]
            self.core.upsert_audio_routing_rule(self._selected_rule_id, track_id=new_tid)
            self.reload_all()
            self.app.set_status(f"[업로드 & 즉시 적용] {self._selected_rule_id} -> {new_tid} ({kname})")
        except Exception as ex:
            messagebox.showerror("업로드 및 적용 오류", str(ex))

    def _on_select(self, _evt=None) -> None:
        sel = self.tree.selection()
        if not sel:
            return
        self._load_track_to_form(sel[0])

    def _load_track_to_form(self, audio_id: str) -> None:
        tr = self.core.get_audio_resource(audio_id)
        self._selected_id = tr["id"]
        self.v_id.set(tr["id"])
        self.v_cat.set(tr.get("category", "bgm"))
        self.v_kname.set(tr.get("korean_name", ""))
        self.v_fname.set(tr.get("filename", ""))
        self.v_path.set(tr.get("path", ""))
        self.v_vol.set(str(tr.get("volume", 0.8)))
        self.v_loop.set(bool(tr.get("loop", True)))
        self.v_target_type.set(tr.get("target_type", "unassigned"))
        self.v_target_ids.set(", ".join(tr.get("target_ids", [])))
        self.txt_desc.delete("1.0", "end")
        self.txt_desc.insert("1.0", tr.get("description", ""))
        self._refresh_target_candidates()

    def _refresh_target_candidates(self) -> None:
        tt = self.v_target_type.get()
        self.lbl_tt_desc.configure(text=AUDIO_TARGET_TYPES.get(tt, ""))
        cands = self.core.list_audio_target_candidates(tt)
        self._candidate_ids = [c["id"] for c in cands]
        current_set = set(self.core.parse_target_ids(self.v_target_ids.get()))
        self.target_listbox.delete(0, "end")
        for idx, c in enumerate(cands):
            self.target_listbox.insert("end", c["label"])
            if c["id"] in current_set:
                self.target_listbox.selection_set(idx)

    def _on_target_listbox_select(self, _evt=None) -> None:
        if not self._candidate_ids:
            return
        picked = [self._candidate_ids[i] for i in self.target_listbox.curselection() if i < len(self._candidate_ids)]
        self.v_target_ids.set(", ".join(picked))

    def _save_selected(self) -> None:
        if not self._selected_id:
            return
        try:
            vol = float(self.v_vol.get())
            desc = self.txt_desc.get("1.0", "end").strip()
            res = self.core.update_audio_resource(
                self._selected_id,
                category=self.v_cat.get(),
                korean_name=self.v_kname.get(),
                english_filename=self.v_fname.get(),
                rename_file=self.v_rename.get(),
                target_type=self.v_target_type.get(),
                target_ids=self.v_target_ids.get(),
                description=desc,
                volume=vol,
                loop=self.v_loop.get(),
            )
            self.reload_all()
            tr = res["track"]
            extra = " (실제 파일명 변경됨)" if res.get("renamed") else ""
            self.app.set_status(f"[오디오 저장] {tr['id']} — {tr['korean_name']} ({tr['filename']}){extra}")
        except Exception as ex:
            messagebox.showerror("오디오 저장 오류", str(ex))

    def _delete_selected(self) -> None:
        if not self._selected_id:
            return
        aid = self._selected_id
        if not messagebox.askyesno("오디오 등록 삭제", f"'{aid}' 항목을 data/audio.json에서 제거하시겠습니까?\n(디스크 파일은 유지됩니다.)"):
            return
        try:
            self.core.delete_audio_resource(aid, delete_file=False)
            self._selected_id = None
            self.reload_all()
            self.app.set_status(f"[오디오 삭제] {aid} 등록 제거 완료")
        except Exception as ex:
            messagebox.showerror("오디오 삭제 오류", str(ex))

    def _upload_dialog(self) -> None:
        fpath = filedialog.askopenfilename(
            title="업로드할 오디오 파일 선택 (.ogg, .wav, .mp3, .flac)",
            filetypes=[("Audio Files", "*.ogg *.wav *.mp3 *.flac"), ("All Files", "*.*")],
        )
        if not fpath:
            return
        src = Path(fpath)
        kname = simpledialog.askstring("한글 곡명 입력", "한글 곡명을 입력하세요:", initialvalue=src.stem, parent=self)
        if not kname:
            return
        default_en = src.name if self.core.is_safe_ascii_filename(src.name) else f"bgm_new_track{src.suffix.lower()}"
        ename = simpledialog.askstring(
            "저장 영문 파일명 입력",
            "저장할 영문 파일명을 입력하세요 (ASCII 영문/숫자/밑줄만 허용):",
            initialvalue=default_en,
            parent=self,
        )
        if not ename:
            return
        try:
            res = self.core.upload_audio_resource(
                src,
                category=self.filter_cat_var.get() if self.filter_cat_var.get() in AUDIO_CATEGORIES else "bgm",
                korean_name=kname,
                english_filename=ename,
                target_type="unassigned",
                description="",
                overwrite=False,
            )
            self._selected_id = res["track"]["id"]
            self.reload_all()
            self.app.set_status(f"[오디오 업로드 완료] {res['track']['path']}")
        except Exception as ex:
            messagebox.showerror("오디오 업로드 오류", str(ex))

    def _scan_unregistered(self) -> None:
        found = self.core.scan_unregistered_audio()
        if not found:
            messagebox.showinfo("미등록 파일 스캔", "assets/music/ 아래 모든 음원 파일이 data/audio.json에 등록되어 있습니다.")
            return
        lines = [f"- {f['path']} ({f['file_size_mb']} MB, 영문명={'OK' if f['ascii_safe'] else '한글/주의'})" for f in found]
        messagebox.showinfo("미등록 오디오 파일 발견", "아래 파일이 아직 data/audio.json에 미등록 상태입니다:\n\n" + "\n".join(lines))

    def _verify_audio(self) -> None:
        res = self.core.verify_audio_resources()
        if res["ok"] and not res["unregistered"]:
            messagebox.showinfo("오디오 무결성 검사", f"PASS: 총 {res['total_tracks']}개 트랙 정상 (누락 0건, 미등록 0건)")
        else:
            msg = f"상태: {'PASS' if res['ok'] else 'FAIL'} | 트랙 {res['total_tracks']}건 | 누락 {res['missing_count']}건 | 미등록 {len(res['unregistered'])}건"
            if res["issues"]:
                msg += "\n\n[오류]\n" + "\n".join(f"- {i}" for i in res["issues"])
            if res["unregistered"]:
                msg += "\n\n[미등록 파일]\n" + "\n".join(f"- {u['path']}" for u in res["unregistered"])
            messagebox.showwarning("오디오 무결성 검사", msg)

    # --- Sub-Tab 3: GameAudioForge Contract Request Builder & Inbox Handlers ---

    def _reload_requests_and_inbox(self) -> None:
        bridge = self.core.get_audio_bridge_config()
        self.vg_peer_dir.set(bridge.get("peer_inbox_dir", ""))
        self.vg_model_id.set(bridge.get("default_model_id", "stabilityai/stable-audio-open-1.0"))

        # Populate unassigned map/boss quick-template picker
        ctx_path = self.core.root / "contracts" / "audio" / "audio_context.json"
        if not ctx_path.exists():
            try:
                self.core.export_audio_contract()
            except Exception:
                pass
        self._missing_bgm_templates = []
        if ctx_path.exists():
            try:
                ctx = json.loads(ctx_path.read_text(encoding="utf-8"))
                for m in ctx.get("maps", []):
                    if not m.get("has_bgm"):
                        self._missing_bgm_templates.append({
                            "label": f"[맵] {m['id']} — {m['name']} (Lv.{m.get('expected_level', 1)})",
                            "job_id": f"bgm_{m['id'].replace('map_', '')}",
                            "name": f"{m['name']} 테마",
                            "category": "bgm",
                            "target_type": "map",
                            "target_ids": m["id"],
                            "prompt": f"East Asian Joseon fantasy RPG field exploration BGM for {m['id']}, Korean daegeum bamboo flute, gayageum strings, atmospheric instrumental loop",
                            "notes": f"{m['name']} 기본 필드 BGM",
                        })
                for b in ctx.get("bosses", []):
                    if not b.get("has_bgm"):
                        self._missing_bgm_templates.append({
                            "label": f"[보스] {b['id']} — {b['name']}",
                            "job_id": f"bgm_boss_{b['id']}",
                            "name": f"{b['name']} 결전",
                            "category": "bgm",
                            "target_type": "boss",
                            "target_ids": b["id"],
                            "prompt": "intense East Asian boss battle game music, thunderous buk and janggu war drums, aggressive bowed haegeum strings, dark brass hits, high energy martial arts combat, instrumental",
                            "notes": f"{b['name']} 전용 보스전 BGM",
                        })
                for st in ctx.get("states", []):
                    if not st.get("has_bgm"):
                        self._missing_bgm_templates.append({
                            "label": f"[상태] {st['id']} — {st['label']}",
                            "job_id": f"bgm_state_{st['id']}",
                            "name": f"{st['label']} 테마",
                            "category": "bgm",
                            "target_type": "state",
                            "target_ids": st["id"],
                            "prompt": f"East Asian Joseon fantasy RPG {st['id']} screen music, traditional Korean daegeum and strings, atmospheric clean mix, instrumental",
                            "notes": f"{st['label']} 상태 BGM",
                        })
            except Exception:
                pass
        self.cb_missing_bgm.configure(values=[t["label"] for t in self._missing_bgm_templates])
        if self._missing_bgm_templates and not self.vg_missing_pick.get():
            self.vg_missing_pick.set(self._missing_bgm_templates[0]["label"])

        # Populate request queue tree
        rows = self.core.list_audio_requests(status=self.vg_status_filter.get())
        prev_q = self._selected_req_id
        for item in self.req_tree.get_children():
            self.req_tree.delete(item)
        for r in rows:
            tids = ", ".join(r.get("target_ids") or [])
            tgt = f"{r.get('target_type', 'unassigned')}: {tids}" if tids else r.get("target_type", "unassigned")
            dur = f"{float(r.get('duration_sec', 0.0)):.1f}s"
            self.req_tree.insert(
                "", "end", iid=r["request_id"],
                values=(r["request_id"], r.get("status", "pending"), r.get("category", "bgm"),
                        r.get("id", ""), r.get("name", ""), dur, tgt),
            )
        if prev_q and self.req_tree.exists(prev_q):
            self.req_tree.selection_set(prev_q)
            self._load_req_to_form(prev_q)
        elif rows:
            self.req_tree.selection_set(rows[0]["request_id"])
            self._load_req_to_form(rows[0]["request_id"])
        else:
            self._reset_req_form()

        self._reload_inbox_only()

    def _reload_inbox_only(self) -> None:
        for item in self.inbox_tree.get_children():
            self.inbox_tree.delete(item)
        for b in self.core.list_audio_inbox():
            self.inbox_tree.insert("", "end", iid=b["batch"], values=(b["batch"], b["format"], b["manifest"]))

    def _browse_peer_dir(self) -> None:
        d = filedialog.askdirectory(title="GameAudioForge 요청서(gaf_batch_v1) 수신 폴더 선택")
        if d:
            self.vg_peer_dir.set(d)

    def _save_bridge_config(self) -> None:
        try:
            self.core.set_audio_bridge_config(
                peer_inbox_dir=self.vg_peer_dir.get().strip(),
                default_model_id=self.vg_model_id.get().strip(),
            )
            self.app.set_status("[GameAudioForge 브릿지] 로컬 경로 설정을 .audio_bridge.json에 저장했습니다.")
        except Exception as ex:
            messagebox.showerror("브릿지 설정 오류", str(ex))

    def _on_req_select(self, _evt=None) -> None:
        sel = self.req_tree.selection()
        if not sel:
            return
        self._load_req_to_form(sel[0])

    def _load_req_to_form(self, req_id: str) -> None:
        try:
            r = self.core.get_audio_request(req_id)
        except Exception:
            return
        self._selected_req_id = r["request_id"]
        self.vq_req_id.set(r["request_id"])
        self.vq_status.set(r.get("status", "pending"))
        self.vq_id.set(r.get("id", ""))
        self.vq_name.set(r.get("name", ""))
        self.vq_cat.set(r.get("category", "bgm"))
        self.vq_variant_of.set(r.get("variant_of", ""))
        self.vq_target_type.set(r.get("target_type", "unassigned"))
        self.vq_target_ids.set(", ".join(r.get("target_ids") or []))
        self.vq_duration.set(str(r.get("duration_sec", 30.0)))
        self.vq_bpm.set(str(r.get("bpm", "")) if r.get("bpm") is not None else "")
        self.vq_vol.set(str(r.get("volume", 0.85)))
        self.vq_lufs.set(str(r.get("target_lufs", -16.0)))
        self.vq_seed.set(str(r.get("seed", 1001)))
        self.vq_steps.set(str(r.get("steps", 100)))
        self.vq_cfg.set(str(r.get("cfg_scale", 7.0)))
        self.vq_xfade.set(str(r.get("crossfade_sec", 1.5)))
        self.vq_loop.set(bool(r.get("loop", r.get("category", "bgm") in ("bgm", "ambience"))))
        self.vq_pmin.set(str(r.get("pitch_min", 0.94)))
        self.vq_pmax.set(str(r.get("pitch_max", 1.06)))
        self.vq_cd.set(str(r.get("cooldown_sec", 0.06)))
        self.vq_voices.set(str(r.get("max_voices", 4)))
        self.vq_notes.set(r.get("notes", ""))
        self.txt_req_prompt.delete("1.0", "end")
        self.txt_req_prompt.insert("1.0", r.get("prompt", ""))

    def _reset_req_form(self) -> None:
        self._selected_req_id = None
        for s in self.req_tree.selection():
            self.req_tree.selection_remove(s)
        self.vq_req_id.set("(신규)")
        self.vq_status.set("pending")
        self.vq_id.set("")
        self.vq_name.set("")
        self.vq_cat.set("bgm")
        self.vq_variant_of.set("")
        self.vq_target_type.set("map")
        self.vq_target_ids.set("")
        self.vq_duration.set("30.0")
        self.vq_bpm.set("90")
        self.vq_vol.set("0.85")
        self.vq_lufs.set("-16.0")
        self.vq_seed.set(str(1001 + len(self.core.list_audio_requests())))
        self.vq_steps.set("100")
        self.vq_cfg.set("7.0")
        self.vq_xfade.set("1.5")
        self.vq_loop.set(True)
        self.vq_pmin.set("0.94")
        self.vq_pmax.set("1.06")
        self.vq_cd.set("0.06")
        self.vq_voices.set("4")
        self.vq_notes.set("")
        self.txt_req_prompt.delete("1.0", "end")

    def _on_req_category_changed(self, _evt=None) -> None:
        if self._selected_req_id is not None:
            return
        cat = self.vq_cat.get()
        if cat in ("bgm", "ambience"):
            self.vq_duration.set("30.0")
            self.vq_lufs.set("-16.0")
            self.vq_steps.set("100")
            self.vq_loop.set(True)
            if self.vq_target_type.get() == "ui":
                self.vq_target_type.set("map")
        elif cat == "ui":
            self.vq_duration.set("0.8")
            self.vq_lufs.set("-18.0")
            self.vq_steps.set("75")
            self.vq_loop.set(False)
            self.vq_target_type.set("ui")
        else:
            self.vq_duration.set("1.2")
            self.vq_lufs.set("-14.0")
            self.vq_steps.set("85")
            self.vq_loop.set(False)
            self.vq_target_type.set("combat")

    def _fill_request_from_missing(self) -> None:
        pick = self.vg_missing_pick.get()
        tpl = next((t for t in self._missing_bgm_templates if t["label"] == pick), None)
        if not tpl:
            messagebox.showinfo("미배정 BGM 없음", "현재 모든 맵/보스/상태가 BGM에 연결되어 있습니다.")
            return
        self._reset_req_form()
        self.vq_id.set(tpl["job_id"])
        self.vq_name.set(tpl["name"])
        self.vq_cat.set(tpl["category"])
        self.vq_target_type.set(tpl["target_type"])
        self.vq_target_ids.set(tpl["target_ids"])
        self.vq_notes.set(tpl["notes"])
        self.txt_req_prompt.delete("1.0", "end")
        self.txt_req_prompt.insert("1.0", tpl["prompt"])
        self.app.set_status(f"[요청 템플릿 채움] {tpl['job_id']} — 내용을 다듬은 뒤 '요청 추가 / 수정 저장'을 클릭하세요.")

    def _save_req_form(self) -> None:
        try:
            prompt_str = self.txt_req_prompt.get("1.0", "end").strip()
            bpm_raw = self.vq_bpm.get().strip()
            bpm_val = int(bpm_raw) if bpm_raw else None
            kwargs = dict(
                job_id=self.vq_id.get().strip(),
                name=self.vq_name.get().strip(),
                category=self.vq_cat.get().strip(),
                prompt=prompt_str,
                duration_sec=float(self.vq_duration.get().strip()),
                bpm=bpm_val,
                volume=float(self.vq_vol.get().strip()),
                loop=bool(self.vq_loop.get()),
                crossfade_sec=float(self.vq_xfade.get().strip()),
                variant_of=self.vq_variant_of.get().strip() or None,
                pitch_min=float(self.vq_pmin.get().strip()),
                pitch_max=float(self.vq_pmax.get().strip()),
                cooldown_sec=float(self.vq_cd.get().strip()),
                max_voices=int(self.vq_voices.get().strip()),
                target_lufs=float(self.vq_lufs.get().strip()),
                seed=int(self.vq_seed.get().strip()),
                steps=int(self.vq_steps.get().strip()),
                cfg_scale=float(self.vq_cfg.get().strip()),
                target_type=self.vq_target_type.get().strip(),
                target_ids=self.vq_target_ids.get().strip(),
                notes=self.vq_notes.get().strip(),
            )
            if self._selected_req_id:
                res = self.core.update_audio_request(
                    self._selected_req_id,
                    status=self.vq_status.get().strip(),
                    **kwargs,
                )
                rid = res["request"]["request_id"]
                self.app.set_status(f"[오디오 요청 수정] {rid} ({res['request']['id']})")
            else:
                res = self.core.add_audio_request(overwrite=False, **kwargs)
                rid = res["request"]["request_id"]
                self._selected_req_id = rid
                self.app.set_status(f"[오디오 요청 추가] {rid} ({res['request']['id']})")
            self._reload_requests_and_inbox()
        except Exception as ex:
            messagebox.showerror("오디오 요청 저장 오류", str(ex))

    def _delete_selected_req(self) -> None:
        if not self._selected_req_id:
            return
        rid = self._selected_req_id
        if not messagebox.askyesno("오디오 요청 삭제", f"요청 '{rid}'를 data/audio_requests.json에서 삭제하시겠습니까?"):
            return
        try:
            self.core.delete_audio_request(rid)
            self._selected_req_id = None
            self._reload_requests_and_inbox()
            self.app.set_status(f"[오디오 요청 삭제] {rid}")
        except Exception as ex:
            messagebox.showerror("오디오 요청 삭제 오류", str(ex))

    def _export_contract_now(self) -> None:
        try:
            res = self.core.export_audio_contract()
            self._reload_requests_and_inbox()
            messagebox.showinfo(
                "계약 컨텍스트 갱신 완료",
                f"contracts/audio/audio_context.json (v{res['contract_version']}) 갱신 완료!\n\n"
                f"- 전체 맵: {res['map_count']}개 (BGM 미배정: {res['missing_map_bgm_count']}개)\n"
                f"- 보스: {res['boss_count']}종 (BGM 미배정: {res['missing_boss_bgm_count']}종)\n"
                f"- 등록 트랙: {res['existing_track_count']}개",
            )
        except Exception as ex:
            messagebox.showerror("계약 내보내기 오류", str(ex))

    def _preview_gaf_json(self) -> None:
        try:
            st = self.vg_status_filter.get()
            if st == "completed":
                st = "all"
            batch_doc, _ = self.core.build_gaf_batch_doc(
                model_id=self.vg_model_id.get().strip() or None,
                status="pending" if st == "all" else st,
            )
            if not batch_doc["jobs"]:
                batch_doc, _ = self.core.build_gaf_batch_doc(
                    model_id=self.vg_model_id.get().strip() or None,
                    status="all",
                )
            pretty = json.dumps(batch_doc, ensure_ascii=False, indent=2)
            dlg = tk.Toplevel(self)
            dlg.title(f"GameAudioForge 계약 문서 미리보기 (gaf_batch_v1 — {len(batch_doc['jobs'])}건)")
            dlg.geometry("760x560")
            dlg.configure(bg=BG_DARK)
            txt = tk.Text(dlg, bg=BG_INPUT, fg=FG_TEXT, font=("Consolas", 9), wrap="none")
            txt.insert("1.0", pretty)
            txt.configure(state="disabled")
            txt.pack(fill="both", expand=True, padx=10, pady=(10, 6))
            bar = ttk.Frame(dlg, padding=(10, 0, 10, 10))
            bar.pack(fill="x")
            def _copy():
                dlg.clipboard_clear()
                dlg.clipboard_append(pretty)
                self.app.set_status("gaf_batch_v1 JSON을 클립보드에 복사했습니다.")
            ttk.Button(bar, text="클립보드 복사", style="Accent.TButton", command=_copy).pack(side="left")
            ttk.Button(bar, text="닫기", command=dlg.destroy).pack(side="right")
        except Exception as ex:
            messagebox.showerror("미리보기 오류", str(ex))

    def _export_gaf_dialog(self, use_peer: bool) -> None:
        try:
            out_path: Optional[str] = None
            if use_peer:
                peer = self.vg_peer_dir.get().strip()
                if not peer:
                    messagebox.showwarning("수신 폴더 미지정", "상단 'GameAudioForge 수신 폴더'를 먼저 지정하고 '경로 저장'을 눌러주세요.")
                    return
                self.core.set_audio_bridge_config(
                    peer_inbox_dir=peer,
                    default_model_id=self.vg_model_id.get().strip(),
                )
                out_path = peer
            else:
                picked = filedialog.asksaveasfilename(
                    title="gaf_batch_v1 계약 문서 저장",
                    defaultextension=".json",
                    initialfile="jangbaek_gaf_batch.json",
                    filetypes=[("JSON Files", "*.json"), ("All Files", "*.*")],
                )
                if not picked:
                    return
                out_path = picked

            st = self.vg_status_filter.get()
            export_status = st if st in ("pending", "sent") else "pending"
            res = self.core.export_gaf_batch(
                out_path=out_path,
                model_id=self.vg_model_id.get().strip() or None,
                status=export_status,
                mark_sent=use_peer,
            )
            self._reload_requests_and_inbox()
            self.app.set_status(f"[gaf_batch_v1 내보내기] {res['job_count']}건 -> {res['out_path']}")
            messagebox.showinfo(
                "gaf_batch_v1 내보내기 완료",
                f"GameAudioForge 계약 문서(gaf_batch_v1) 생성 완료!\n\n"
                f"- 저장 경로: {res['out_path']}\n"
                f"- 포함 작업 수: {res['job_count']}건\n"
                f"- 요청 ID: {', '.join(res['request_ids'])}\n"
                f"- 상태 전환: {'pending -> sent 완료' if res['marked_sent'] else '유지'}",
            )
        except Exception as ex:
            messagebox.showerror("gaf_batch_v1 내보내기 오류", str(ex))

    def _import_inbox_action(self, dry_run: bool) -> None:
        sel = self.inbox_tree.selection()
        batch_name = sel[0] if sel else None
        try:
            res = self.core.import_audio_inbox(
                batch=batch_name,
                overwrite=bool(self.vg_import_overwrite.get()),
                dry_run=dry_run,
                archive=True,
            )
            lines = []
            for r in res["results"]:
                if dry_run:
                    lines.append(
                        f"[{r['batch']}] ({r['detected_format']}) 트랙 {r['tracks_count']}건 / 규칙 {r['rules_count']}건 준비됨"
                    )
                else:
                    lines.append(
                        f"[{r['batch']}] ({r['detected_format']}) 트랙 {r['imported_tracks_count']}건 반입, "
                        f"요청 완료 {len(r.get('completed_request_ids', []))}건"
                    )
            if not dry_run:
                self.reload_all()
                self.app.set_status(f"[수신함 반입 완료] {res['processed_batches']}개 배치 처리 완료")
            messagebox.showinfo(
                "수신함 Dry-Run 검증 PASS" if dry_run else "수신함 일괄 반입 완료",
                "\n".join(lines),
            )
        except Exception as ex:
            messagebox.showerror("수신함 처리 오류", str(ex))

    def _import_custom_folder_dialog(self) -> None:
        d = filedialog.askdirectory(title="GameAudioForge 결과물 폴더 선택 (data/audio.json 또는 export_tracks.json 포함)")
        if not d:
            return
        try:
            dr = self.core.import_audio_bundle(d, overwrite=bool(self.vg_import_overwrite.get()), dry_run=True)
            preview_lines = [f"- {pt['id']} -> {pt['target_path']} ({pt['korean_name']})" for pt in dr["tracks_planned"][:12]]
            if len(dr["tracks_planned"]) > 12:
                preview_lines.append(f"... 외 {len(dr['tracks_planned']) - 12}건")
            ok_go = messagebox.askyesno(
                f"납품 번들 반입 확인 ({dr['detected_format']})",
                f"감지 포맷: {dr['detected_format']}\n"
                f"반입 대상: 트랙 {dr['tracks_count']}건 / 규칙 {dr['rules_count']}건\n\n"
                + "\n".join(preview_lines)
                + "\n\n지금 assets/music/ 및 data/audio.json에 반입하시겠습니까?",
            )
            if not ok_go:
                return
            imp = self.core.import_audio_bundle(d, overwrite=bool(self.vg_import_overwrite.get()), dry_run=False)
            self.reload_all()
            self.app.set_status(f"[번들 반입 완료] {imp['imported_tracks_count']}트랙 반영 ({imp['detected_format']})")
            messagebox.showinfo(
                "번들 반입 완료",
                f"트랙 {imp['imported_tracks_count']}건 / 규칙 {imp['imported_rules_count']}건 반입 완료!\n"
                f"자동 완료된 요청: {len(imp.get('completed_request_ids', []))}건\n"
                f"무결성 검사: {'PASS' if imp['ok'] else 'WARN'}",
            )
        except Exception as ex:
            messagebox.showerror("번들 반입 오류", str(ex))


def launch_gui(core: Optional[DesignerCore] = None) -> int:
    app = DesignerApp(core)
    app.mainloop()
    return 0
