import hashlib
import json
import re
import shutil
from dataclasses import asdict, dataclass
from pathlib import Path
from tempfile import TemporaryDirectory
from uuid import uuid4

import tomli_w

from .process import atomic_write, digest_file, fingerprint
from .shader_backend import Entry

SCHEMA = 1
HEX_DIGEST = re.compile(r"[0-9a-f]{64}")


def read_json(path: Path) -> object:
    try:
        return json.loads(path.read_text())
    except (OSError, ValueError):
        return None


def write_json(path: Path, value: object) -> None:
    encoded = json.dumps(value, sort_keys=True).encode()
    if not path.is_file() or path.read_bytes() != encoded:
        atomic_write(path, encoded)


@dataclass(frozen=True)
class Artifact:
    entry: str
    sha256: str


class ShaderCache:
    def __init__(self, output: Path, extension: str) -> None:
        self.output = output
        self.cache = output / "cache"
        self.extension = extension

    def blob(self, digest: str) -> Path:
        return Path("blobs") / f"{digest}.{self.extension}"

    def lookup(self, job: Path, inputs: dict[str, str], recipe: str) -> Artifact | None:
        record = read_json(job)
        if not isinstance(record, dict):
            return None
        dependencies = record.get("dependencies")
        sha256 = record.get("sha256")
        entry = record.get("entry")
        if (
            not isinstance(dependencies, list)
            or not all(isinstance(p, str) for p in dependencies)
            or not isinstance(sha256, str)
            or not HEX_DIGEST.fullmatch(sha256)
            or not isinstance(entry, str)
            or not entry
        ):
            return None
        key = self.job_key(inputs, dependencies, recipe)
        path = self.cache / self.blob(sha256)
        if key is None or key != record.get("key") or not path.is_file():
            return None
        return Artifact(entry, sha256) if digest_file(path) == sha256 else None

    @staticmethod
    def job_key(inputs: dict[str, str], dependencies: list[str], recipe: str) -> str | None:
        if any(path not in inputs for path in dependencies):
            return None
        return fingerprint([recipe, [(path, inputs[path]) for path in dependencies]])

    def record(
        self, job: Path, library: Path, artifact: Artifact, dependencies: list[str], key: str
    ) -> None:
        blob = self.cache / self.blob(artifact.sha256)
        if not blob.is_file() or digest_file(blob) != artifact.sha256:
            atomic_write(blob, library.read_bytes())
        write_json(job, {**asdict(artifact), "dependencies": dependencies, "key": key})

    def publish(
        self,
        target: str,
        backend: str,
        entries: list[Entry],
        artifacts: dict[str, Artifact],
    ) -> Path:
        rows = []
        blobs = {}
        for entry in entries:
            artifact = artifacts[entry.id]
            blob = self.blob(artifact.sha256)
            blobs[blob] = artifact.sha256
            rows.append(
                {
                    "id": entry.id,
                    "stage": entry.stage,
                    "entry": artifact.entry,
                    "path": blob.as_posix(),
                    "sha256": artifact.sha256,
                }
            )
        manifest = tomli_w.dumps(
            {
                "schema_version": SCHEMA,
                "target": target,
                "backend": backend,
                "entries": rows,
            }
        ).encode()
        digest = hashlib.sha256(manifest).hexdigest()
        generations = self.output / "generations"
        generations.mkdir(exist_ok=True)
        generation = generations / digest
        active = self.output / "active"
        if active.is_symlink():
            target_path = active.readlink()
            if target_path.parent == Path("generations") and re.fullmatch(
                rf"{digest}(?:-[0-9a-f]{{32}})?", target_path.name
            ):
                active_generation = self.output / target_path
                if package_matches(active_generation, manifest, blobs):
                    return active_generation

        if generation.exists() and not package_matches(generation, manifest, blobs):
            # Preserve the immutable generation if a reader still holds its path.
            generation = generations / f"{digest}-{uuid4().hex}"
        if not generation.exists():
            with TemporaryDirectory(dir=generations) as scratch:
                staged = Path(scratch) / "package"
                (staged / "blobs").mkdir(parents=True)
                for blob in blobs:
                    shutil.copyfile(self.cache / blob, staged / blob)
                (staged / "manifest.toml").write_bytes(manifest)
                staged.rename(generation)
        with TemporaryDirectory(dir=self.output) as scratch:
            link = Path(scratch) / "active"
            link.symlink_to(generation.relative_to(self.output))
            link.replace(active)
        return generation


def package_matches(root: Path, manifest: bytes, blobs: dict[Path, str]) -> bool:
    try:
        return (root / "manifest.toml").read_bytes() == manifest and all(
            digest_file(root / blob) == digest for blob, digest in blobs.items()
        )
    except OSError:
        return False
