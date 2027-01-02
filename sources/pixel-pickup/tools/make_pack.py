"""Write manifest, layered bilingual settings and notices for LENS PICKUP 1.2.3."""
from __future__ import annotations

import json
import shutil
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PACK = ROOT / "packs/pixel-pickup"


def slider(id_, label, label_en, default, lo, hi, step, unit="×", unit_en="×", appearance=None):
    c = {"id": id_, "label": label, "labelEn": label_en, "type": "slider", "default": default,
         "min": lo, "max": hi, "step": step, "unit": unit, "unitEn": unit_en}
    if appearance:
        c["appearance"] = appearance
    return c


def toggle(id_, label, label_en, default=True, appearance=None):
    c = {"id": id_, "label": label, "labelEn": label_en, "type": "toggle", "default": default}
    if appearance:
        c["appearance"] = appearance
    return c


def select(id_, label, label_en, default, options, appearance=None):
    c = {"id": id_, "label": label, "labelEn": label_en, "type": "select", "default": default,
         "options": [{"value": i, "label": a, "labelEn": b} for i, (a, b) in enumerate(options)]}
    if appearance:
        c["appearance"] = appearance
    return c


def main():
    PACK.mkdir(parents=True, exist_ok=True)
    (PACK / "shaders").mkdir(exist_ok=True)
    manifest = {
        "version": 1, "id": "pixel-pickup", "name": "透镜拾音器", "nameEn": "Lens Pickup",
        "description": "96×36 玻璃微透镜阵 + 倍频器式热力频谱：16 段 FFT 用 Catmull-Rom 插值到全部 96 列，形成一条连续流动的频谱天际线（无分塔、无竖缝）；底部冷青、中段薄荷绿、高处柠檬黄、峰值珊瑚橙，峰值灯悬在塔顶停留再回落。32 点示波化成横贯镜阵的香槟色光带；按键先亮珊瑚星芒，再荡开一圈空心方环与穿过镜片、弯折彩带的折射波。",
        "descriptionEn": "A 96 x 36 glass micro-lens array with an Octave-inspired thermal spectrum: 16 FFT bands are Catmull-Rom interpolated across all 96 lenses into one continuous peak skyline (no block towers, no vertical seams). Cool cyan base, mint-green middle, lime-yellow upper and coral-orange peaks; a dotted line of floating peak-hold lamps hangs above the bars. 32 oscilloscope samples form a champagne light seam. A key press lights a coral spark, throws a hollow square ring and sends a refraction wave through the glass that bends the ribbons.",
        "kind": "native", "abi": 1, "renderer": "d3d11", "entry": "wallpaper.dll",
        "settings": "settings.json", "preview": "cover.jpg", "packVersion": "1.2.3",
    }
    settings = {
        "version": 1, "presentation": "layered",
        "groups": [
            {
                "id": "console", "label": "拾音器", "labelEn": "Pickup", "entity": "拾音器", "entityEn": "Pickup",
                "advancedLabel": "律动", "advancedLabelEn": "Groove",
                "controls": [
                    toggle("heatColorEnabled", "热度换色", "Heat-reactive colours", True, "enabled"),
                    slider("sceneBrightness", "场景亮度", "Scene brightness", 1.0, 0.0, 2.0, 0.05, appearance="brightness"),
                    select("moodPalette", "热度配色", "Heat palette", 0, [
                        ("棱镜蓝", "Prism Blue"), ("电台琥珀", "Amber Radio"),
                        ("莓果夜色", "Berry Night"), ("橄榄磁带", "Olive Tape")], "color"),
                    slider("motionSpeed", "律动速度", "Groove speed", 1.0, 0.0, 2.0, 0.05),
                ],
            },
            {
                "id": "field", "label": "波形线", "labelEn": "Waveform", "entity": "波形线", "entityEn": "Waveform",
                "advancedLabel": "波形起伏", "advancedLabelEn": "Wave height",
                "controls": [
                    toggle("fieldEnabled", "显示波形线", "Show waveform line", True, "enabled"),
                    slider("fieldBrightness", "波形亮度", "Waveform brightness", 1.0, 0.0, 2.0, 0.05, appearance="brightness"),
                    slider("fieldResponse", "波形起伏", "Wave height", 1.0, 0.0, 2.0, 0.05),
                ],
            },
            {
                "id": "audio", "label": "音乐拾音", "labelEn": "Music Pickup", "entity": "音乐拾音", "entityEn": "Music Pickup",
                "advancedLabel": "拾音反应", "advancedLabelEn": "Pickup response",
                "controls": [
                    toggle("audioEnabled", "拾取系统声音", "Pick up system audio", True, "enabled"),
                    slider("audioGain", "拾音频感度", "Pickup sensitivity", 1.0, 0.20, 3.00, 0.05),
                    slider("audioTail", "频段余音", "Band tail", 1.0, 0.25, 2.00, 0.05),
                ],
            },
            {
                "id": "peak", "label": "峰值灯", "labelEn": "Peak Lamps", "entity": "峰值灯", "entityEn": "Peak Lamps",
                "advancedLabel": "峰值保持", "advancedLabelEn": "Peak hold",
                "controls": [
                    toggle("peakEnabled", "显示峰值灯", "Show peak lamps", True, "enabled"),
                    slider("peakBrightness", "峰值灯亮度", "Peak lamp brightness", 1.0, 0.0, 2.0, 0.05, appearance="brightness"),
                    slider("peakHold", "峰值停留", "Peak hold time", 0.35, 0.05, 1.50, 0.05, "秒", "s"),
                ],
            },
            {
                "id": "lens", "label": "镜片", "labelEn": "Lens", "entity": "镜片", "entityEn": "Lens",
                "advancedLabel": "玻璃质感", "advancedLabelEn": "Glass",
                "controls": [
                    slider("lensPolish", "镜面高光", "Surface polish", 1.0, 0.0, 2.0, 0.05, appearance="brightness"),
                    slider("lensChroma", "棱边色散", "Edge dispersion", 1.0, 0.0, 2.0, 0.05),
                    slider("lensBeam", "彩带亮度", "Caustic ribbons", 1.0, 0.0, 2.0, 0.05, appearance="brightness"),
                ],
            },
            {
                "id": "burst", "label": "按键折射", "labelEn": "Key Refraction", "entity": "按键折射", "entityEn": "Key Refraction",
                "advancedLabel": "折射波", "advancedLabelEn": "Refraction wave",
                "controls": [
                    toggle("burstEnabled", "启用按键折射", "Enable key refraction", True, "enabled"),
                    slider("burstBrightness", "星芒亮度", "Spark brightness", 1.0, 0.0, 2.0, 0.05, appearance="brightness"),
                    slider("burstReach", "折射范围", "Ripple reach", 1.0, 0.45, 1.8, 0.05),
                    slider("burstSpeed", "折射速度", "Ripple speed", 1.0, 0.35, 2.2, 0.05),
                    slider("lensRipple", "折射强度", "Ripple strength", 1.0, 0.0, 2.0, 0.05),
                ],
            },
            {
                "id": "hold", "label": "长按采样", "labelEn": "Hold Sampling", "entity": "长按采样", "entityEn": "Hold Sampling",
                "advancedLabel": "蓄能与释放", "advancedLabelEn": "Charge & release",
                "controls": [
                    toggle("holdEnabled", "启用长按采样", "Enable hold sampling", True, "enabled"),
                    slider("holdBrightness", "蓄能亮度", "Sampling brightness", 1.0, 0.0, 2.0, 0.05, appearance="brightness"),
                    slider("holdChargeTime", "蓄满时间", "Charge time", 0.55, 0.20, 1.50, 0.05, "秒", "s"),
                    slider("holdPower", "释放倍率", "Release power", 1.0, 0.40, 2.00, 0.05),
                ],
            },
            {
                "id": "overdrive", "label": "热度爆表", "labelEn": "Overheat", "entity": "热度爆表", "entityEn": "Overheat",
                "advancedLabel": "触发规则", "advancedLabelEn": "Trigger rule",
                "controls": [
                    toggle("overdriveEnabled", "启用热度爆表", "Enable overheat", True, "enabled"),
                    slider("overdrivePower", "爆表强度", "Overheat strength", 1.0, 0.40, 2.00, 0.05, appearance="brightness"),
                    slider("overdriveThreshold", "触发连击", "Trigger combo", 6, 3, 16, 1, "次", "keys"),
                    slider("overdriveWindow", "连击窗口", "Combo window", 1.35, 0.50, 2.50, 0.05, "秒", "s"),
                ],
            },
        ],
    }
    (PACK / "manifest.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf-8")
    (PACK / "settings.json").write_text(json.dumps(settings, ensure_ascii=False, indent=2), encoding="utf-8")
    shutil.copy2(ROOT / "engine/pickup.dll", PACK / "wallpaper.dll")
    notice = (
        "LENS PICKUP / 透镜拾音器 1.2.3 — Pixel Pickup fused with the glass-lens language of "
        "Action75's 'Lenticular / 透镜列阵' wallpaper.\n"
        "Personal, non-commercial use. The 96 x 36 rounded glass micro-lens array, 96-column continuous thermal spectrum, peak-hold lamps, hollow square key rings, procedural lens bevel / "
        "sheen / speculars, refracted caustic ribbons, chromatic rims, audio-reactive FFT spectrum "
        "and oscilloscope, key refraction ripple, hold register, overheat and palette ramps were "
        "written for this pack. No external images, fonts, audio or third-party artwork are embedded; "
        "the design language of 'Lenticular / kb-lenticular' and the thermal ramp / peak lamps / square key rings of 'Octave Rail / kb-octave' were studied only as visual references, "
        "with no assets or code reused.\n\n"
        "Native plug-in includes nlohmann/json 3.12.0 (MIT, Copyright 2013-2025 Niels Lohmann).\n"
        "Action75 Wallpaper native author ABI by blackwhite-poi (Apache-2.0).\n"
    )
    (PACK / "NOTICE.txt").write_text(notice, encoding="utf-8")
    print("pixel-pickup manifest/settings written")


if __name__ == "__main__":
    main()
