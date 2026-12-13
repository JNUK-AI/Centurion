#!/usr/bin/env python3
"""ASD-STE100 Issue 9 prose linter for Doxygen XML and compiler diagnostics."""

from __future__ import annotations

import pathlib
import re
import sys
import xml.etree.ElementTree as ET


CONTRACTIONS = {
    "aren't", "can't", "couldn't", "didn't", "doesn't", "don't", "hadn't",
    "hasn't", "haven't", "he's", "isn't", "it's", "let's", "mightn't",
    "mustn't", "shan't", "she's", "shouldn't", "that's", "there's", "they're",
    "wasn't", "we're", "weren't", "what's", "who's", "won't", "wouldn't",
    "you're",
}

BANNED_WORDS = {
    "utilize", "utilizes", "utilized", "utilizing",
    "perform", "performs", "performed", "performing",
    "currently", "various", "simply", "just", "easily", "please",
    "should", "might", "could", "etc", "via", "whether",
    "ensure", "ensures", "ensured", "ensuring",
    "leverage", "leverages", "leveraged", "leveraging",
    "facilitate", "facilitates", "facilitated", "facilitating",
    "handle", "handles", "handled", "handling",
    "actually", "basically", "properly", "appropriate",
    "attempt", "attempts", "attempted", "attempting",
    "obtain", "obtains", "obtained", "obtaining",
    "we", "our", "ours",
}

BANNED_PHRASES = [
    r"\be\.g\.",
    r"\bi\.e\.",
    r"\betc\.",
    r"\bis\s+done\s+by\b",
    r"\bare\s+performed\s+by\b",
    r"\bwas\s+created\s+by\b",
    r"\bwill\s+be\b",
]

IMPERATIVE_VERBS = {
    "add", "allocate", "analyze", "append", "assert", "build", "check",
    "classify", "clear", "compile", "compute", "construct", "convert",
    "create", "decode", "define", "emit", "encode", "enforce", "enter",
    "evaluate", "execute", "exit", "find", "format", "generate", "get",
    "increment", "initialize", "insert", "inspect", "link", "load", "lower",
    "mangle", "map", "match", "move", "open", "parse", "pop", "print",
    "push", "read", "record", "register", "reject", "remove", "report",
    "require", "resolve", "return", "run", "scan", "select", "set", "skip",
    "solve", "sort", "start", "stop", "store", "test", "tokenize", "track",
    "translate", "update", "use", "validate", "verify", "write",
}

CODE_TAGS = {"computeroutput", "programlisting", "verbatim"}


def extract_prose(elem: ET.Element) -> str:
    """Extract plain prose from a Doxygen XML element, skipping code blocks."""
    parts: list[str] = []
    if elem.tag in CODE_TAGS:
        return " code "
    if elem.text:
        parts.append(elem.text)
    for child in elem:
        if child.tag in CODE_TAGS:
            parts.append(" code ")
        else:
            parts.append(extract_prose(child))
        if child.tail:
            parts.append(child.tail)
    return " ".join(parts)


def split_sentences(text: str) -> list[str]:
    """Split prose into candidate sentences."""
    cleaned = re.sub(r"\[[^\]]+\]", "", text)
    cleaned = re.sub(r"\s+", " ", cleaned).strip()
    if not cleaned:
        return []
    raw = re.split(r"(?<=[.!?])\s+", cleaned)
    return [s.strip() for s in raw if s.strip()]


def check_sentence(origin: str, sentence: str, violations: list[str]) -> None:
    """Validate a single sentence against ASD-STE100 rules."""
    lower = sentence.lower()

    for pattern in BANNED_PHRASES:
        if re.search(pattern, lower):
            violations.append(f"{origin}: banned phrase matching '{pattern}' in '{sentence}'")

    raw_tokens = re.findall(r"[A-Za-z0-9_']+", lower)
    for tok in raw_tokens:
        if tok in CONTRACTIONS:
            violations.append(f"{origin}: contraction '{tok}' in '{sentence}'")
        if tok in BANNED_WORDS:
            violations.append(f"{origin}: unapproved word '{tok}' in '{sentence}'")

    words = [w for w in raw_tokens if w]
    if not words:
        return

    is_procedural = words[0] in IMPERATIVE_VERBS
    limit = 20 if is_procedural else 25
    if len(words) > limit:
        kind = "procedural" if is_procedural else "descriptive"
        violations.append(
            f"{origin}: {kind} sentence has {len(words)} words (max {limit}): '{sentence}'"
        )


def lint_doxygen_xml(xml_dir: pathlib.Path, violations: list[str]) -> tuple[int, int]:
    """Lint all Doxygen XML files in xml_dir."""
    xml_files = sorted(xml_dir.glob("*.xml"))
    description_count = 0
    tags_to_check = {"briefdescription", "detaileddescription", "parameterdescription"}

    for xml_file in xml_files:
        try:
            tree = ET.parse(xml_file)
        except ET.ParseError as exc:
            violations.append(f"{xml_file}: XML parse error: {exc}")
            continue
        root = tree.getroot()
        for elem in root.iter():
            if elem.tag not in tags_to_check:
                continue
            prose = extract_prose(elem).strip()
            if not prose:
                continue
            description_count += 1
            for sentence in split_sentences(prose):
                check_sentence(xml_file.name, sentence, violations)

    return len(xml_files), description_count


def lint_diagnostics_cpp(diag_cpp: pathlib.Path, violations: list[str]) -> int:
    """Lint diagnostic template string literals in Diagnostics.cpp."""
    if not diag_cpp.exists():
        violations.append(f"Diagnostics file not found: {diag_cpp}")
        return 0
    text = diag_cpp.read_text(encoding="utf-8")
    # Match return "..."; strings inside templateFor(DiagnosticId)
    strings = re.findall(r'return\s+"([^"]+)";', text)
    for msg in strings:
        for sentence in split_sentences(msg):
            check_sentence(f"{diag_cpp.name} diagnostic", sentence, violations)
    return len(strings)


def main() -> int:
    """Run the ASD-STE100 linter on Doxygen XML and diagnostic templates."""
    if len(sys.argv) < 3:
        print("Usage: ste100_lint.py <doxygen_xml_dir> <diagnostics_cpp>", file=sys.stderr)
        return 2

    xml_dir = pathlib.Path(sys.argv[1])
    diag_cpp = pathlib.Path(sys.argv[2])

    if not xml_dir.is_dir():
        print(f"Doxygen XML directory not found: {xml_dir}", file=sys.stderr)
        return 2

    violations: list[str] = []
    xml_files, desc_count = lint_doxygen_xml(xml_dir, violations)
    diag_count = lint_diagnostics_cpp(diag_cpp, violations)

    print(
        f"STE100 lint summary: xml_files={xml_files}, "
        f"descriptions={desc_count}, diagnostics={diag_count}, "
        f"violations={len(violations)}"
    )
    for item in violations:
        print(f"  [STE100 VIOLATION] {item}", file=sys.stderr)

    return 1 if violations else 0


if __name__ == "__main__":
    sys.exit(main())
