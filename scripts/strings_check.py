"""Check the app's translations against the default English strings and config/locales.txt.

The rules:

- config/locales.txt holds one `<BCP 47 tag> <resource qualifier>` pair per line, each tag and qualifier once,
  never English (the default, values/), and every language has its plural categories below;
- the modules are the folders `<module>/src/res` whose values/ holds strings; the default strings of a module are
  every <string> and <plurals> of its values/*.xml, minus those marked translatable="false";
- every listed locale has a values-<qualifier> folder in every module that has default strings, and that folder
  holds exactly the module's translatable keys: none missing, none extra, no untranslatable key, no key twice;
- a <string> keeps the placeholders of its default (%1$s, %2$d...: same indexes, same conversions, as often);
- a <plurals> has exactly the quantities CLDR gives its language, and every item keeps the placeholders of the
  default's `other` item;
- a text has no bare apostrophe or double quote (aapt2 drops them or fails: write \\' or \\", or the typographic ’);
- every file parses as XML, and every values-<locale> folder of a module is in the list (values-id and values-tl
  are refused: Android reads Indonesian from values-in, and Filipino is values-fil).

Usage: strings_check.py [--root <repository>]. Standard library only, so it runs in the tools image through
scripts/lint-strings.sh (`just lint-scripts`).
"""

import argparse
import os
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

# CLDR plural categories (cardinals) per language of the list; English for the default. A language joins the list
# with its categories here (https://www.unicode.org/cldr/charts/latest/supplemental/language_plural_rules.html,
# checked against CLDR's common/supplemental/plurals.xml). A key is a language, or a full tag when CLDR gives that
# region its own rules (pt-PT): plural_categories() tries the full tag first, then its language.
PLURALS = {
    "en": {"one", "other"},
    "af": {"one", "other"},
    "ca": {"one", "many", "other"},
    "da": {"one", "other"},
    "de": {"one", "other"},
    "es": {"one", "many", "other"},
    "eu": {"one", "other"},
    "fi": {"one", "other"},
    "fil": {"one", "other"},
    "fr": {"one", "many", "other"},
    "ga": {"one", "two", "few", "many", "other"},
    "gl": {"one", "many", "other"},
    "id": {"other"},
    "is": {"one", "other"},
    "it": {"one", "many", "other"},
    "ms": {"other"},
    "nb": {"one", "other"},
    "nl": {"one", "other"},
    "pl": {"one", "few", "many", "other"},
    "pt": {"one", "many", "other"},
    # CLDR's pt_PT has its own rule for one (1 only, where pt also takes 0), with the same categories.
    "pt-PT": {"one", "many", "other"},
    "ru": {"one", "few", "many", "other"},
    "sq": {"one", "other"},
    "sv": {"one", "other"},
    "sw": {"one", "other"},
    "tr": {"one", "other"},
}

# Qualifiers Android does not use for a language, with the one it does. Indonesian is values-in (the platform keeps
# the old code); Filipino is values-fil (the platform's canonical code, which it also matches for a Tagalog request:
# libandroidfw treats tl and fil as one language and writes tl as fil).
WRONG_QUALIFIERS = {"id": "Indonesian is read from values-in on Android", "tl": "Filipino is values-fil on Android"}


def plural_categories(tag):
    """The CLDR cardinal categories of a tag (fr, pt-BR, pt-PT, fil...), or None when PLURALS lacks it."""
    return PLURALS.get(tag) or PLURALS.get(tag.split("-")[0])


TAG = re.compile(r"[a-z]{2,3}(-[A-Z]{2})?")
QUALIFIER = re.compile(r"[a-z]{2,3}(-r[A-Z]{2})?")
# A values folder whose qualifier is a locale (language, optional region, or the b+ form), nothing else after it.
LOCALE_FOLDER = re.compile(r"values-((?:[a-z]{2,3}(?:-r[A-Z]{2})?)|(?:b\+[A-Za-z0-9+]+))")
# A format placeholder; %% is a literal percent sign and is skipped by the caller.
PLACEHOLDER = re.compile(r"%(?:(\d+)\$)?[-#+ 0,(]*\d*(?:\.\d+)?([a-zA-Z])")
SKIPPED_DIRS = {"build", "third_party", "node_modules", ".git", ".gradle", ".worktrees"}


class StringsError(Exception):
    """config/locales.txt cannot be read."""


def read_locales(path):
    """The (tag, qualifier) pairs of config/locales.txt, in file order."""
    pairs = []
    if not path.is_file():
        raise StringsError(f"{path.name}: missing")
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split()
        if len(parts) != 2:
            raise StringsError(f"locales.txt:{number}: expected '<tag> <qualifier>', got {line!r}")
        tag, qualifier = parts
        if not TAG.fullmatch(tag):
            raise StringsError(f"locales.txt:{number}: {tag!r} is not a language tag like fr or pt-BR")
        if not QUALIFIER.fullmatch(qualifier):
            raise StringsError(f"locales.txt:{number}: {qualifier!r} is not a resource qualifier like fr or pt-rBR")
        language = tag.split("-")[0]
        if language == "en":
            raise StringsError(f"locales.txt:{number}: English is the default (values/) and is never listed")
        if plural_categories(tag) is None:
            raise StringsError(
                f"locales.txt:{number}: no plural categories for {language!r}: add them to PLURALS in strings_check.py"
            )
        wrong = qualifier.split("-")[0]
        if wrong in WRONG_QUALIFIERS:
            raise StringsError(f"locales.txt:{number}: {WRONG_QUALIFIERS[wrong]}, not values-{wrong}")
        if any(tag == t for t, _ in pairs):
            raise StringsError(f"locales.txt:{number}: {tag} listed twice")
        if any(qualifier == q for _, q in pairs):
            raise StringsError(f"locales.txt:{number}: qualifier {qualifier} listed twice")
        pairs.append((tag, qualifier))
    return pairs


def placeholders(text):
    """The sorted placeholders of a text, as (index, conversion); unnumbered ones count in order from 1."""
    found = []
    implicit = 0
    stripped = text.replace("%%", "")
    for match in PLACEHOLDER.finditer(stripped):
        index, conversion = match.groups()
        if index is None:
            implicit += 1
            index = str(implicit)
        found.append((int(index), conversion))
    return sorted(found)


def text_of(element):
    """The text of a <string> or <item>, inner markup (<b>, <xliff:g>...) included."""
    return "".join(element.itertext())


def quote_problems(text):
    """What aapt2 would mangle in a text: a bare apostrophe or double quote."""
    problems = []
    stripped = text.strip()
    quoted = len(stripped) >= 2 and stripped.startswith('"') and stripped.endswith('"')
    body = stripped[1:-1] if quoted else text
    escaped = False
    for char in body:
        if escaped:
            escaped = False
            continue
        if char == "\\":
            escaped = True
        elif char == "'" and not quoted:
            problems.append("a bare apostrophe (write \\' or the typographic ’)")
        elif char == '"':
            problems.append('a bare double quote (write \\")')
    return sorted(set(problems))


def read_values(folder, errors):
    """The strings of one values folder: name -> ("string", text, translatable) or ("plurals", {quantity: text}, ...)."""
    entries = {}
    for file in sorted(folder.glob("*.xml")):
        try:
            root = ET.parse(file).getroot()
        except ET.ParseError as error:
            errors.append(f"{file}: not valid XML: {error}")
            continue
        for element in root:
            if element.tag not in ("string", "plurals", "string-array"):
                continue
            name = element.get("name")
            if not name:
                errors.append(f"{file}: a <{element.tag}> without a name")
                continue
            if name in entries:
                errors.append(f"{file}: {name} is defined twice in {folder.name}")
                continue
            translatable = element.get("translatable", "true") != "false"
            if element.tag == "string":
                text = text_of(element)
                for problem in quote_problems(text):
                    errors.append(f"{file}: {name} has {problem}")
                entries[name] = ("string", text, translatable, file)
            elif element.tag == "plurals":
                items = {}
                for item in element.findall("item"):
                    quantity = item.get("quantity")
                    if quantity in items:
                        errors.append(f"{file}: {name} has quantity {quantity} twice")
                    text = text_of(item)
                    for problem in quote_problems(text):
                        errors.append(f"{file}: {name} ({quantity}) has {problem}")
                    items[quantity] = text
                entries[name] = ("plurals", items, translatable, file)
            else:
                errors.append(f"{file}: {name}: <string-array> is not supported by the check yet, use <string>s")
    return entries


def modules(root):
    """The res folders of the modules that hold default strings, sorted."""
    found = []
    for res in sorted(root.glob("*/src/res")):
        if res.parts[-3] in SKIPPED_DIRS or res.parts[-3].startswith("."):
            continue
        values = res / "values"
        if values.is_dir() and any(values.glob("*.xml")):
            found.append(res)
    return found


def check_locale(res, tag, qualifier, defaults, errors):
    """Check one module's values-<qualifier> against its defaults."""
    folder = res / f"values-{qualifier}"
    translatable = {name: entry for name, entry in defaults.items() if entry[2]}
    if not translatable:
        return
    if not folder.is_dir():
        errors.append(f"{folder}: missing ({tag} is listed in config/locales.txt)")
        return
    entries = read_values(folder, errors)
    for name in sorted(set(translatable) - set(entries)):
        errors.append(f"{folder}: {name} is missing")
    for name in sorted(set(entries) - set(defaults)):
        errors.append(f"{entries[name][3]}: {name} is not a key of the default strings")
    for name in sorted(set(entries) & set(defaults) - set(translatable)):
        errors.append(f"{entries[name][3]}: {name} is translatable=\"false\" in values/ and must not be translated")
    wanted_quantities = plural_categories(tag)
    for name in sorted(set(entries) & set(translatable)):
        kind, value, _, file = entries[name]
        default_kind, default_value, _, _ = translatable[name]
        if kind != default_kind:
            errors.append(f"{file}: {name} is a <{kind}>, the default is a <{default_kind}>")
            continue
        if kind == "string":
            if placeholders(value) != placeholders(default_value):
                errors.append(
                    f"{file}: {name} has placeholders {placeholders(value)}, the default has {placeholders(default_value)}"
                )
            continue
        quantities = set(value)
        if quantities != wanted_quantities:
            errors.append(
                f"{file}: {name} has quantities {sorted(quantities)}, {tag} needs exactly {sorted(wanted_quantities)}"
            )
        wanted = placeholders(default_value.get("other", ""))
        for quantity, text in sorted(value.items(), key=lambda kv: str(kv[0])):
            if placeholders(text) != wanted:
                errors.append(
                    f"{file}: {name} ({quantity}) has placeholders {placeholders(text)}, the default has {wanted}"
                )


def check(root):
    """Every problem found, as messages; empty when the translations are complete."""
    errors = []
    if not (root / "config" / "locales.txt").exists() and not modules(root):
        return []  # Not an Android repository (the lints' own fixtures): nothing to check.
    try:
        locales = read_locales(root / "config" / "locales.txt")
    except StringsError as error:
        return [str(error)]
    listed = {qualifier for _, qualifier in locales}
    for res in modules(root):
        defaults = read_values(res / "values", errors)
        for name, entry in sorted(defaults.items()):
            if entry[0] == "plurals" and entry[2] and set(entry[1]) != PLURALS["en"]:
                errors.append(f"{entry[3]}: {name} has quantities {sorted(entry[1])}, English needs one and other")
        for folder in sorted(res.glob("values-*")):
            match = LOCALE_FOLDER.fullmatch(folder.name)
            if not folder.is_dir() or not match:
                continue
            if match.group(1) not in listed:
                wrong = match.group(1).split("-")[0]
                hint = f" ({WRONG_QUALIFIERS[wrong]})" if wrong in WRONG_QUALIFIERS else ""
                errors.append(f"{folder}: values-{match.group(1)} is not listed in config/locales.txt{hint}")
        for tag, qualifier in locales:
            check_locale(res, tag, qualifier, defaults, errors)
    return errors


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parent.parent)
    args = parser.parse_args(argv)
    errors = check(args.root)
    prefix = str(args.root) + os.sep
    for error in errors:
        print(f"strings-check: {error.replace(prefix, '')}", file=sys.stderr)
    if errors:
        return 1
    path = args.root / "config" / "locales.txt"
    locales = read_locales(path) if path.exists() else []
    names = ", ".join(tag for tag, _ in locales) or "none yet"
    print(f"strings-check: translations complete ({len(locales)} locales: {names})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
