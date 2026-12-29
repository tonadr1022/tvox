import os
import shutil
import sys
import tomllib
from dataclasses import dataclass
from pathlib import Path
from tempfile import TemporaryDirectory

import pytest
from tvox_tools import shaders
from tvox_tools.process import ToolError
from tvox_tools.shader_backend import CompiledShader, Entry, read_depfile
from tvox_tools.shaders import Settings, Snapshot, cook_locked


class FakeBackend:
    name = "metal"
    extension = "metallib"

    def __init__(self) -> None:
        self.identity = "test compiler 1"
        self.reflections: list[str] = []
        self.compiles: list[str] = []
        self.fail: str | None = None
        self.change: Path | None = None

    def reflect(self, source: Path, scratch: Path) -> list[tuple[str, str]]:
        self.reflections.append(source.name)
        return [(name, "compute") for name in source.read_text().split()]

    def compile(self, source: Path, entry: Entry, scratch: Path) -> CompiledShader:
        self.compiles.append(entry.id)
        if entry.name == self.fail:
            raise ToolError("compiler failure")
        if self.change is not None:
            self.change.write_text("changed during compile")
        dependencies = [source, *source.parent.glob(f"{source.stem}.h")]
        blob = scratch / "output"
        blob.write_bytes(entry.id.encode() + b"".join(path.read_bytes() for path in dependencies))
        return CompiledShader(blob, dependencies, entry.name)


@dataclass
class Fixture:
    root: Path
    backend: FakeBackend
    output: Path
    settings: Settings

    @property
    def passes(self) -> Path:
        return self.root / self.settings.source_root

    def cook(self) -> Path:
        self.backend.compiles.clear()
        self.backend.reflections.clear()
        snapshot = Snapshot.read(self.root, self.settings)
        with TemporaryDirectory(dir=self.root) as scratch:
            return cook_locked(
                self.root,
                self.settings,
                "metal",
                self.output,
                self.backend,
                snapshot,
                Path(scratch),
                2,
            )


@pytest.fixture
def fixture(tmp_path: Path) -> Fixture:
    passes = tmp_path / "passes"
    passes.mkdir()
    (passes / "post.slang").write_text("vs_main fs_main")
    (passes / "post.h").write_text("shared")
    (passes / "basic.slang").write_text("compute_main")
    output = tmp_path / "output"
    output.mkdir()
    return Fixture(tmp_path, FakeBackend(), output, Settings(Path("passes"), (), "", "", ""))


def entries(path: Path) -> dict[str, dict[str, str]]:
    manifest = tomllib.loads((path / "manifest.toml").read_text())
    return {entry["id"]: entry for entry in manifest["entries"]}


def test_warm_and_shared_header(fixture: Fixture) -> None:
    first = fixture.cook()
    active = fixture.output / "active"
    assert active.readlink() == Path("generations") / first.name
    pinned = active.resolve(strict=True)
    assert len(fixture.backend.compiles) == 3
    assert fixture.cook() == first
    assert fixture.backend.compiles == fixture.backend.reflections == []
    (fixture.passes / "post.h").write_text("updated layout")
    second = fixture.cook()
    assert second != first
    assert active.resolve(strict=True) == second
    assert pinned == first and (pinned / "manifest.toml").is_file()
    assert set(fixture.backend.compiles) == {"post:vs_main", "post:fs_main"}
    assert entries(first)["basic:compute_main"] == entries(second)["basic:compute_main"]


def test_entry_changes_and_include_removal(fixture: Fixture) -> None:
    first = fixture.cook()
    (fixture.passes / "post.slang").write_text("vs_main fragment")
    (fixture.passes / "basic.slang").unlink()
    (fixture.passes / "add.slang").write_text("new_entry")
    (fixture.passes / "post.h").unlink()
    second = fixture.cook()
    assert set(entries(first)) == {"post:vs_main", "post:fs_main", "basic:compute_main"}
    assert set(entries(second)) == {"post:vs_main", "post:fragment", "add:new_entry"}
    assert (fixture.output / "active").resolve(strict=True) == second


def test_failure_keeps_active_and_reuses_successful_jobs(fixture: Fixture) -> None:
    first = fixture.cook()
    (fixture.passes / "post.h").write_text("changed")
    fixture.backend.fail = "fs_main"
    with pytest.raises(ToolError, match="post:fs_main"):
        fixture.cook()
    assert (fixture.output / "active").resolve(strict=True) == first
    fixture.backend.fail = None
    assert fixture.cook() != first
    assert fixture.backend.compiles == ["post:fs_main"]


def test_input_changes_during_compile_discard_results(fixture: Fixture) -> None:
    first = fixture.cook()
    header = fixture.passes / "post.h"
    header.write_text("changed")
    fixture.backend.change = header
    with pytest.raises(ToolError, match="inputs changed"):
        fixture.cook()
    assert (fixture.output / "active").resolve(strict=True) == first
    fixture.backend.change = None
    assert fixture.cook() != first
    assert set(fixture.backend.compiles) == {"post:vs_main", "post:fs_main"}


def test_tool_and_cache_changes(fixture: Fixture) -> None:
    fixture.cook()
    fixture.backend.identity = "test compiler 2"
    generation = fixture.cook()
    assert len(fixture.backend.compiles) == 3
    row = entries(generation)["basic:compute_main"]
    blob = generation / row["path"]
    cache_blob = fixture.output / "cache" / row["path"]
    cache_blob.write_bytes(b"invalid")
    assert fixture.cook() == generation
    assert fixture.backend.compiles == ["basic:compute_main"]
    blob.write_bytes(b"invalid")
    repaired = fixture.cook()
    assert repaired != generation
    assert fixture.backend.compiles == []
    assert fixture.cook() == repaired


def test_incomplete_publication_keeps_active(
    fixture: Fixture, monkeypatch: pytest.MonkeyPatch
) -> None:
    last = fixture.cook()
    (fixture.passes / "post.h").write_text("update layout")
    copyfile = shutil.copyfile

    def interrupt(*_args: object, **_kwargs: object) -> None:
        raise OSError("publication interrupted")

    monkeypatch.setattr(shutil, "copyfile", interrupt)
    with pytest.raises(OSError, match="publication interrupted"):
        fixture.cook()
    assert (fixture.output / "active").resolve(strict=True) == last
    assert list((fixture.output / "generations").iterdir()) == [last]
    monkeypatch.setattr(shutil, "copyfile", copyfile)
    assert fixture.cook() != last
    assert fixture.backend.compiles == []


def test_depfile_escapes(tmp_path: Path) -> None:
    depfile = tmp_path / "shader.d"
    depfile.write_text("out\\ name.metal: /tmp/pass.slang /tmp/a\\ b.h \\\n /tmp/$$cache.h\n")
    assert read_depfile(depfile) == [
        Path("/tmp/pass.slang"),
        Path("/tmp/a b.h"),
        Path("/tmp/$cache.h"),
    ]


@pytest.mark.skipif(
    sys.platform != "darwin" or not os.environ.get("TVOX_TEST_SLANGC"),
    reason="Set TVOX_TEST_SLANGC to run the offline Metal compiler test",
)
def test_real_metal_cook(tmp_path: Path, monkeypatch: pytest.MonkeyPatch, capsys) -> None:
    root = tmp_path / "checkout with spaces"
    shutil.copytree(shaders.ROOT / "resources/shaders", root / "resources/shaders")
    shutil.copytree(
        shaders.ROOT / "third_party/NoGraphicsAPI/include",
        root / "third_party/NoGraphicsAPI/include",
    )
    shutil.copytree(
        shaders.ROOT / "third_party/NoGraphicsAPI/utility/include",
        root / "third_party/NoGraphicsAPI/utility/include",
    )
    monkeypatch.setattr(shaders, "CONFIG", root / "resources/shaders/cook.toml")
    monkeypatch.setattr(shaders, "ROOT", root)
    slang = os.environ["TVOX_TEST_SLANGC"]
    output = tmp_path / "shader output"
    first = shaders.cook("metal", output, slang, 3)
    cooked = entries(first)
    assert {"post_process:vs_main", "post_process:fs_main"} <= cooked.keys()
    assert {
        "reset_meshlet_range_count:cs_reset_meshlet_range_count",
        "build_instance_meshlet_ranges:cs_build_instance_meshlet_ranges",
        "prepare_meshlet_culling:cs_prepare_meshlet_culling",
        "cull_meshlets:cs_cull_primary_meshlets",
        "build_primary_cull_args:cs_build_primary_cull_args",
        "draw_visible_meshlets:ms_emit_meshlet",
        "draw_visible_meshlets:fs_shade_meshlet",
        "build_hiz_pyramid:cs_build_hiz_pyramid",
        "cull_meshlets:cs_retest_deferred_meshlets",
        "build_retest_draw_args:cs_build_retest_draw_args",
    } <= cooked.keys()
    count = len(cooked)
    assert f"Shaders: {count} compiled, 0 cached" in capsys.readouterr().err
    assert shaders.cook("metal", output, slang, 3) == first
    assert f"Shaders: 0 compiled, {count} cached" in capsys.readouterr().err

    header = root / "resources/shaders/passes/post_process_shared.h"
    header.write_text(header.read_text() + "\n// test dependency invalidation\n")
    shaders.cook("metal", output, slang, 3)
    post_stages = sum(shader_id.startswith("post_process:") for shader_id in cooked)
    assert (
        f"Shaders: {post_stages} compiled, {count - post_stages} cached" in capsys.readouterr().err
    )

    probe = root / "resources/shaders/passes/probe.slang"
    probe.write_text('[shader("compute")]\n[numthreads(1, 1, 1)] void main() {}\n')
    added = shaders.cook("metal", output, slang, 3)
    assert entries(added)["probe:main"]["entry"] == "main_0"
    probe.unlink()
    removed = shaders.cook("metal", output, slang, 3)
    assert "probe:main" not in entries(removed)

    probe.write_text(
        '#include "shader_base.h"\n'
        "struct Root { uint32* output; uint32 value; uint32 padding; };\n"
        "[[vk::binding(0)]] ConstantBuffer<Root> occupied;\n"
        '[shader("compute")]\n'
        "[numthreads(1, 1, 1)]\n"
        "void probe(GPU_ENTRY_ROOT(Root)) { *g_entry_root.output = occupied.value; }\n"
    )
    with pytest.raises(ToolError, match=r"GPU_ENTRY_ROOT must bind to Metal buffer\(0\)"):
        shaders.cook("metal", output, slang, 3)
    assert (output / "active").resolve(strict=True) == removed
