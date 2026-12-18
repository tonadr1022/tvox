import argparse
import fcntl
import os
import sys
import tomllib
from concurrent.futures import ThreadPoolExecutor
from dataclasses import asdict, dataclass
from pathlib import Path
from tempfile import TemporaryDirectory

from .process import ROOT, ToolError, digest_file, fingerprint, run
from .shader_backend import Backend, CompiledShader, Entry, MetalBackend
from .shader_cache import SCHEMA, Artifact, ShaderCache, read_json, write_json

CONFIG = ROOT / "resources/shaders/cook.toml"
OVERLAY_SOURCE = Path("third_party/NoGraphicsAPI/include/NoGraphicsAPI/shader.slang")
OVERLAY_PATCH = Path("resources/shaders/nographicsapi-pr23.patch")
OVERLAY_FILE = Path("include/NoGraphicsAPI/shader.slang")
DEFAULT_OUTPUT = ROOT / "build/shaders"


@dataclass(frozen=True)
class Settings:
    source_root: Path
    include_roots: tuple[Path, ...]
    sdk: str
    deployment_target: str
    metal_standard: str
    config: Path | None = None

    @classmethod
    def load(cls, config: Path, target: str) -> "Settings":
        contents = tomllib.loads(config.read_text())
        targets = contents.get("targets")
        profile = targets.get(target) if isinstance(targets, dict) else None
        if not isinstance(profile, dict):
            raise ToolError(f"Unknown shader target {target!r} in {config}")
        if profile.get("backend") != "metal":
            raise ToolError(f"Unsupported shader backend for target {target!r}")
        source_root = contents.get("source_root")
        include_roots = contents.get("include_roots")
        if (
            not isinstance(source_root, str)
            or not isinstance(include_roots, list)
            or not all(isinstance(path, str) and path for path in include_roots)
        ):
            raise ToolError(f"Expected a source root and ordered include roots in {config}")
        paths = tuple(map(Path, (source_root, *include_roots)))
        if any(path.is_absolute() or ".." in path.parts or path == Path(".") for path in paths):
            raise ToolError(f"Shader input roots must be checkout-relative directories in {config}")
        for field in ("sdk", "deployment_target", "metal_standard"):
            if not isinstance(profile.get(field), str) or not profile[field]:
                raise ToolError(f"Missing shader profile field {field!r} in {config}")
        return cls(
            paths[0],
            paths[1:],
            profile["sdk"],
            profile["deployment_target"],
            profile["metal_standard"],
            config,
        )


@dataclass(frozen=True)
class Snapshot:
    modules: list[str]
    inputs: dict[str, str]

    @classmethod
    def read(cls, root: Path, settings: Settings) -> "Snapshot":
        paths = {OVERLAY_SOURCE, OVERLAY_PATCH}
        for directory in {settings.source_root, *settings.include_roots}:
            full_path = root / directory
            if not full_path.is_dir():
                raise ToolError(f"Missing shader input directory {full_path}")
            paths.update(path.relative_to(root) for path in full_path.rglob("*") if path.is_file())
        modules = sorted(
            path.relative_to(settings.source_root).as_posix()
            for path in paths
            if path.is_relative_to(settings.source_root) and path.suffix == ".slang"
        )
        return cls(modules, {path.as_posix(): digest_file(root / path) for path in sorted(paths)})


def prepare_overlay(root: Path, scratch: Path) -> Path:
    output = scratch / OVERLAY_FILE
    output.parent.mkdir(parents=True)
    run(["patch", "-f", "-o", output, root / OVERLAY_SOURCE, "-i", root / OVERLAY_PATCH], cwd=root)
    return scratch / "include"


@dataclass(frozen=True)
class Job:
    entry: Entry
    record: Path
    recipe: str


def discover(
    backend: Backend,
    source_root: Path,
    snapshot: Snapshot,
    key: str,
    scratch: Path,
    record: Path,
) -> list[Entry]:
    cached = read_json(record)
    if isinstance(cached, dict) and cached.get("key") == key:
        try:
            entries = [Entry(**row) for row in cached["entries"]]
            if all(isinstance(value, str) for entry in entries for value in asdict(entry).values()):
                return entries
        except (KeyError, TypeError):
            pass

    entries = []
    for module in snapshot.modules:
        try:
            entries.extend(
                Entry(module, name, stage)
                for name, stage in backend.reflect(source_root / module, scratch)
            )
        except ToolError as error:
            raise ToolError(f"Discovering entries in {module}\n{error}") from error
    ids = {entry.id for entry in entries}
    if len(ids) != len(entries):
        raise ToolError("Duplicate shader ID in Slang reflection")
    entries.sort(key=lambda entry: entry.id)
    print(f"Reflection: scanned {len(snapshot.modules)} modules", file=sys.stderr)
    return entries


def compile_job(backend: Backend, source_root: Path, scratch: Path, job: Job) -> CompiledShader:
    destination = scratch / job.record.stem
    destination.mkdir()
    try:
        return backend.compile(source_root / job.entry.module, job.entry, destination)
    except (ToolError, OSError) as error:
        raise ToolError(
            f"Compiling {job.entry.id} ({backend.name}, {job.entry.stage})\n{error}"
        ) from error


def dependency_paths(
    root: Path, scratch: Path, source: Path, dependencies: list[Path]
) -> list[str]:
    patched = (scratch / OVERLAY_FILE).resolve()
    paths = {source.relative_to(root).as_posix()}
    for dependency in dependencies:
        resolved = (root / dependency).resolve()
        if resolved == patched:
            paths.update((OVERLAY_SOURCE.as_posix(), OVERLAY_PATCH.as_posix()))
        elif resolved.is_relative_to(root):
            paths.add(resolved.relative_to(root).as_posix())
        else:
            raise ToolError(f"Shader dependency is outside the configured checkout: {resolved}")
    return sorted(paths)


def cook_locked(
    root: Path,
    settings: Settings,
    target: str,
    output_dir: Path,
    backend: Backend,
    snapshot: Snapshot,
    scratch: Path,
    parallelism: int,
) -> Path:
    cache = ShaderCache(output_dir, backend.extension)
    source_root = root / settings.source_root
    recipe = [
        SCHEMA,
        target,
        backend.identity,
        settings.source_root.as_posix(),
        [path.as_posix() for path in settings.include_roots],
    ]
    recipe_key = fingerprint([recipe, sorted(snapshot.inputs)])
    discovery_key = fingerprint([recipe, snapshot.modules, snapshot.inputs])
    discovery = cache.cache / "discovery.json"
    entries = discover(backend, source_root, snapshot, discovery_key, scratch, discovery)
    artifacts: dict[str, Artifact] = {}
    pending: list[Job] = []
    for entry in entries:
        record = cache.cache / "jobs" / f"{fingerprint(entry.id)}.json"
        job = Job(entry, record, fingerprint([recipe_key, asdict(entry)]))
        if artifact := cache.lookup(record, snapshot.inputs, job.recipe):
            artifacts[entry.id] = artifact
        else:
            pending.append(job)

    compiled: list[tuple[Job, CompiledShader]] = []
    errors = []
    if pending:
        with ThreadPoolExecutor(max_workers=parallelism) as executor:
            futures = [
                (job, executor.submit(compile_job, backend, source_root, scratch, job))
                for job in pending
            ]
            for job, future in futures:
                try:
                    compiled.append((job, future.result()))
                except ToolError as error:
                    errors.append(str(error))

    if Snapshot.read(root, settings) != snapshot or (
        settings.config is not None and Settings.load(settings.config, target) != settings
    ):
        raise ToolError("Shader inputs changed during the cook. Run the cook again.")
    write_json(
        discovery,
        {
            "key": discovery_key,
            "entries": [asdict(entry) for entry in entries],
        },
    )
    for job, output in compiled:
        dependencies = dependency_paths(
            root, scratch, source_root / job.entry.module, output.dependencies
        )
        key = cache.job_key(snapshot.inputs, dependencies, job.recipe)
        if key is None:
            missing = sorted(set(dependencies) - snapshot.inputs.keys())
            raise ToolError(f"{job.entry.id} uses dependencies outside the input roots: {missing}")
        artifact = Artifact(output.native_entry, digest_file(output.library))
        cache.record(job.record, output.library, artifact, dependencies, key)
        artifacts[job.entry.id] = artifact
        if output.diagnostics:
            print(output.diagnostics, file=sys.stderr)
    if errors:
        raise ToolError("\n\n".join(errors))

    generation = cache.publish(target, backend.name, entries, artifacts)
    print(
        f"Shaders: {len(compiled)} compiled, {len(entries) - len(compiled)} cached", file=sys.stderr
    )
    return generation


def cook(target: str, output: Path, slang: str, parallelism: int) -> Path:
    # fcntl is part of the current macOS host implementation.
    output = output.resolve()
    settings = Settings.load(CONFIG, target)
    if any(
        output.is_relative_to(ROOT / directory)
        for directory in (settings.source_root, *settings.include_roots)
    ):
        raise ToolError("The shader output directory must be outside the shader input roots")
    output.mkdir(parents=True, exist_ok=True)
    with (output / ".lock").open("ab") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        with TemporaryDirectory(dir=output) as temporary:
            scratch = Path(temporary)
            snapshot = Snapshot.read(ROOT, settings)
            overlay = prepare_overlay(ROOT, scratch)
            includes = tuple(ROOT / path for path in settings.include_roots)
            backend = MetalBackend(
                slang,
                settings.sdk,
                settings.deployment_target,
                settings.metal_standard,
                (overlay, *includes),
            )
            return cook_locked(
                ROOT, settings, target, output, backend, snapshot, scratch, parallelism
            )


def main() -> int:
    parser = argparse.ArgumentParser(description="Cook and publish shader assets.")
    parser.add_argument("--target", default="metal")
    parser.add_argument(
        "--output", type=Path, default=Path(os.environ.get("TVOX_SHADER_OUTPUT", DEFAULT_OUTPUT))
    )
    parser.add_argument("--slangc", default=os.environ.get("TVOX_SLANGC", "slangc"))
    parser.add_argument("--jobs", type=int, default=min(8, os.cpu_count() or 1))
    parser.add_argument(
        "--stage-resources", type=Path, help="Stage cooked shaders under this app resource root."
    )
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")

    try:
        generation = cook(args.target, args.output, args.slangc, args.jobs)
        if args.stage_resources is not None:
            stage = args.stage_resources.absolute() / "shaders"
            if stage.is_symlink() or (stage / "blobs").is_symlink():
                raise ToolError(f"Shader staging directories must be regular directories: {stage}")
            stage.mkdir(parents=True, exist_ok=True)
            run(
                [
                    "rsync",
                    "-rc",
                    "--delay-updates",
                    "--delete-after",
                    "--include=/manifest.toml",
                    "--include=/blobs/",
                    f"--include=/blobs/*.{MetalBackend.extension}",
                    "--exclude=*",
                    f"{generation}/",
                    f"{stage}/",
                ]
            )
        print(generation)
    except (ToolError, OSError, ValueError) as error:
        print(error, file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        return 130
    return 0
