import json
import re
import shutil
from dataclasses import dataclass
from pathlib import Path
from typing import Protocol

from .process import ToolError, capture, digest_file, run


@dataclass(frozen=True)
class Entry:
    module: str
    name: str
    stage: str

    @property
    def id(self) -> str:
        return f"{Path(self.module).with_suffix('').as_posix()}:{self.name}"


@dataclass(frozen=True)
class CompiledShader:
    library: Path
    dependencies: list[Path]
    native_entry: str
    diagnostics: str = ""


class Backend(Protocol):
    @property
    def name(self) -> str: ...

    @property
    def extension(self) -> str: ...

    @property
    def identity(self) -> object: ...

    def reflect(self, source: Path, scratch: Path) -> list[tuple[str, str]]: ...

    def compile(self, source: Path, entry: Entry, scratch: Path) -> CompiledShader: ...


def read_depfile(path: Path) -> list[Path]:
    # Slang writes Make-style paths. Only unescaped whitespace separates prerequisites.
    contents = path.read_text().replace("\\\n", " ")
    _, separator, inputs = contents.partition(": ")
    if not separator:
        raise ToolError(f"Invalid Slang depfile {path}")
    tokens = re.findall(r"(?:\\.|[^\s\\])+", inputs)
    return [Path(re.sub(r"\\(.)", r"\1", token).replace("$$", "$")) for token in tokens]


class MetalBackend:
    name = "metal"
    extension = "metallib"

    def __init__(
        self,
        slang: str,
        sdk: str,
        deployment_target: str,
        standard: str,
        include_dirs: tuple[Path, ...],
    ) -> None:
        compiler = shutil.which(slang)
        if compiler is None:
            raise ToolError(f"Slang compiler {slang!r} was not found. Set TVOX_SLANGC or --slangc.")
        self.slang = Path(compiler).resolve()
        version_result = capture([self.slang, "-version"])
        version = (version_result.stdout + version_result.stderr).strip()
        match = re.match(r"(\d+)\.(\d+)(?:\.(\d+))?", version)
        if match is None or tuple(int(part or 0) for part in match.groups()) < (2026, 18, 2):
            raise ToolError(
                f"Slang 2026.18.2 or newer is required. Found {version} at {self.slang}."
            )

        xcrun: list[str | Path] = ["xcrun", "--sdk", sdk]
        self.metal = [*xcrun, "metal"]
        self.metallib = [*xcrun, "metallib"]
        self.flags = (
            "-target",
            "metal",
            "-DNOGRAPHICSAPI_METAL",
            "-fvk-use-c-layout",
            "-matrix-layout-row-major",
        )
        self.includes = tuple(f"-I{directory}" for directory in include_dirs)
        self.native_flags = (f"-std={standard}", "-target", f"air64-apple-macos{deployment_target}")
        compiler_library = self.slang.parent.parent / "lib/libslang-compiler.dylib"
        self.identity = {
            "slang": [
                version,
                digest_file(self.slang),
                digest_file(compiler_library) if compiler_library.is_file() else None,
            ],
            "metal": run([*self.metal, "--version"]),
            "metallib": digest_file(Path(run([*xcrun, "--find", "metallib"]))),
            "sdk": [
                sdk,
                run([*xcrun, "--show-sdk-version"]),
                run([*xcrun, "--show-sdk-build-version"]),
            ],
            "flags": self.flags,
            "native_flags": self.native_flags,
            "entry_root_abi": ["g_entry_root", 0],
        }

    def reflect(self, source: Path, scratch: Path) -> list[tuple[str, str]]:
        layout = scratch / "reflection.json"
        layout.unlink(missing_ok=True)
        run(
            [
                self.slang,
                source,
                *self.flags,
                *self.includes,
                "-no-codegen",
                "-reflection-json",
                layout,
            ]
        )
        entries = json.loads(layout.read_text()).get("entryPoints", [])
        return [(entry["name"], entry["stage"]) for entry in entries]

    def compile(self, source: Path, entry: Entry, scratch: Path) -> CompiledShader:
        metal = scratch / "shader.metal"
        air = scratch / "shader.air"
        library = scratch / "shader.metallib"
        dependencies = scratch / "shader.d"
        layout = scratch / "reflection.json"
        result = capture(
            [
                self.slang,
                source,
                *self.flags,
                *self.includes,
                "-entry",
                entry.name,
                "-stage",
                entry.stage,
                "-depfile",
                dependencies,
                "-reflection-json",
                layout,
                "-o",
                metal,
            ]
        )
        uses_entry_root = any(
            parameter["name"] == "g_entry_root"
            for reflected_entry in json.loads(layout.read_text())["entryPoints"]
            for parameter in reflected_entry.get("parameters", [])
        )
        if uses_entry_root:
            # Slang can report an entry-relative index in JSON, even when Metal uses another slot.
            slots = re.findall(
                r"\bentryPointParams_g_entry_root(?:_\d+)?\s*\[\[buffer\((\d+)\)\]\]",
                metal.read_text(),
            )
            if slots != ["0"]:
                raise ToolError(f"GPU_ENTRY_ROOT must bind to Metal buffer(0), got slots {slots}")

        # Reflection reports the source name even when the Metal emitter renames the export.
        renamed = re.search(
            rf"entry point '{re.escape(entry.name)}' has been renamed to '(\w+)'", result.stderr
        )
        run([*self.metal, *self.native_flags, "-c", metal, "-o", air])
        run([*self.metallib, air, "-o", library])
        return CompiledShader(
            library,
            read_depfile(dependencies),
            renamed[1] if renamed else entry.name,
            result.stderr.strip(),
        )
