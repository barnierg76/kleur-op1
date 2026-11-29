#!/usr/bin/env python3
"""Writes src/recipe.json: what the pack is and what it asks of the base.

  python tools/make_recipe.py

The recipe is plain JSON and may be changed by hand too. `state_bytes` is KLEUR_BYTES of src/kleur.h, and 21888 is
VP_PL_WORDS of src/vp_tables.h: change them together.
"""
import json
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HEAD, PLATE_WORDS = 1024, 21888
STATE = HEAD + HEAD + (HEAD + 2 * 4 * (1 << 14)) + (2 * HEAD + 2 * 4 * (1 << 16) + 4 * PLATE_WORDS + 4 * (1 << 18)) + (HEAD + 2 * 4 * (1 << 16))
FILES = ["synth", "drum", "master"]


def value(name, start):
    return {"name": name, "low": 0, "high": 100, "start": start}


RECIPE = {
    "about": "Kleur for the OP-1 Field: BARNIR's plug-in Kleur as one effect in the unit's own lists of effects (open-field, levels 7, 8 and 10). Four modules in a row, each on or off: colour, motion, space, wear, five types each. The four knobs are the modules' amounts; a knob's click switches its module, shift and a click picks its type, shift and a turn sets its tone. It changes no place of the firmware and needs the base. build.py builds it.",
    "name": "kleur", "version": 5, "interface": 1, "build": "barnir_kleur",
    "sources": ["barnir/kleur/kleur_chain.cpp", "barnir/kleur/kleur_colour.cpp", "barnir/kleur/kleur_motion.cpp",
                "barnir/kleur/kleur_space.cpp", "barnir/kleur/kleur_wear.cpp", "barnir/kleur/kleur_page.cpp",
                "barnir/kleur/kleur_card.s"],
    "works_with": [], "serves": [], "exports": [], "pictures": [],
    "card": {"level": 10, "frame": "kleur_frame", "pick": None, "pictures": False, "input": "kleur_input", "asks": [
        {"kind": "effect", "name": "kleur", "rides": "punch", "mono": False, "tails": False, "cycles": 84000,
         "state_bytes": STATE, "state_align": 32, "process": "kleur_process", "reset": None, "shown": "kleur_shown",
         "params": [value("colour", 50), value("motion", 40), value("space", 45), value("wear", 50)]},
        {"kind": "keeps", "name": "kleur", "changed": "kleur_changed",
         "keys": [{"name": "kleur_types", "files": FILES}, {"name": "kleur_tones", "files": FILES}]},
    ]},
    "marks": [], "named": True, "sum": True, "path": None,
}

with open(os.path.join(ROOT, "src", "recipe.json"), "w", encoding="utf-8", newline="\n") as f:
    f.write(json.dumps(RECIPE, indent=2, ensure_ascii=False) + "\n")
print("src/recipe.json written; state_bytes %d" % STATE)
