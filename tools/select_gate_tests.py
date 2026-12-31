"""Select affected unit tests for local verification.

Read the configured CTest inventory and the Ninja build graph after the build.
Keep the complete tier when any changed input has no known consumer.
"""
import json
from pathlib import Path
import re
import subprocess
import sys


def changed_files(root: Path) -> set[str]:
    """Collect tracked changes and new files with unambiguous path boundaries."""
    paths = set()
    for args in (("diff", "--no-renames", "--name-only", "-z", "HEAD", "--"),
                 ("ls-files", "-z", "--others", "--exclude-standard")):
        data = subprocess.check_output(["git", *args], cwd=root)
        paths.update(item.decode() for item in data.split(b"\0") if item)
    return paths


def affected(graph: dict[str, set[str]], inputs: set[str]) -> set[str]:
    """Keep every unit test if any input lacks a dependency edge."""
    result = set()
    for item in inputs:
        consumers = {name for name, deps in graph.items() if item in deps}
        if not consumers:
            print(f"No test dependency for {item}. Keeping all units.", file=sys.stderr)
            return set(graph)
        result.update(consumers)
    return result or set(graph)


def unit_graph(build: Path) -> dict[str, set[str]]:
    """Find transitive build inputs for each unit executable."""
    data = subprocess.check_output(["ctest", "--show-only=json-v1", "-L", "^unit$"], cwd=build)
    graph = {}
    for test in json.loads(data)["tests"]:
        executable = Path(test["command"][0])
        if executable.parent != build:
            continue
        inputs = subprocess.check_output(["ninja", "-t", "inputs", executable.name],
                                         cwd=build, text=True)
        graph[test["name"]] = set(inputs.splitlines())
    return graph


def header_objects(build: Path, headers: set[str]) -> set[str]:
    """Map each included project header to the objects that read it."""
    objects = set()
    seen = set()
    target = ""
    records = subprocess.check_output(["ninja", "-t", "deps"], cwd=build, text=True)
    for line in records.splitlines():
        if ": #deps " in line:
            target = line.partition(": #deps ")[0] if line.endswith("(VALID)") else ""
        elif line.strip() in headers:
            if not target:
                return headers
            seen.add(line.strip())
            objects.add(target)
    return objects | (headers - seen)


def changed_inputs(root: Path) -> set[str]:
    """Resolve source and header changes after the incremental build."""
    paths = {str(root / name) for name in changed_files(root)}
    headers = {path for path in paths if path.endswith((".hpp", ".h"))}
    if headers:
        paths = (paths - headers) | header_objects(root / "build", headers)
    return paths


def exclusions(root: Path, module: str) -> str:
    """Exclude only unit executables with no matching input."""
    inputs = {f"libcompiler_{module}.a"} if module else changed_inputs(root)
    graph = unit_graph(root / "build")
    keep = affected(graph, inputs)
    print(f"Selected {len(keep)}/{len(graph)} unit executables. Keeping script tests.", file=sys.stderr)
    return "|".join(f"^{re.escape(name)}$" for name in sorted(set(graph) - keep))


def main() -> None:
    """Leave the tier intact if the local graph is unavailable."""
    try:
        print(exclusions(Path.cwd(), sys.argv[1]))
    except (OSError, subprocess.CalledProcessError, LookupError, ValueError) as error:
        print(f"Cannot resolve dependencies. Keeping all tests. {error}", file=sys.stderr)


if __name__ == "__main__":
    main()
