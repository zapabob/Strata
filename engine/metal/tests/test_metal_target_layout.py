"""Check the Metal source graph on hosts without an Apple SDK or a device."""

from collections import Counter
from pathlib import Path
import re
import unittest


ROOT = Path(__file__).resolve().parents[1]
ENGINE = ROOT.parent
CMAKE = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
HOST = ROOT / "src/dsv41"


def names_in_glob(variable, directory):
    """Expand the corresponding '*.cpp' glob minus CMake's explicit exclusions."""
    args = re.search(rf"list\(REMOVE_ITEM {variable}\s+([^)]*)\)", CMAKE).group(1)
    removed = {Path(p).name for p in args.split()}
    return {p.stem for p in (ROOT / directory).glob("*.cpp") if p.name not in removed}


class MetalLayout(unittest.TestCase):
    def test_target_and_option_names_are_unique_after_glob_expansion(self):
        explicit = re.findall(r"^\s*add_(?:library|executable|custom_target)\(([\w.-]+)\s", CMAKE, re.M)
        targets = Counter(explicit)
        targets.update(names_in_glob("STRATA_METAL_TESTS", "tests"))
        for name in ("strata_ds4", "ds4_rt_mm", "ds4_rt_gpu", "dsu_ref_vs_ggml", "ds4_dq_parity",
                     "ds4_route_guard_parity", "dsu_parity", "mtp_rows_test", "f16_auto_test"):
            self.assertEqual(targets[name], 1, name)
        self.assertEqual([name for name, count in targets.items() if count > 1], [])
        options = re.findall(r"^\s*option\((\w+)", CMAKE, re.M)
        self.assertEqual(len(set(options)), len(options))
        self.assertEqual(CMAKE.count("strata_metal_ggml()"), 1)
        self.assertRegex(CMAKE, r"if\(STRATA_BUILD_TESTS AND TARGET ggml-base AND TARGET ggml-cpu\)[^)]*"
                                r"add_executable\(dsu_ref_vs_ggml")
        self.assertNotIn("target_link_libraries(strata_metal_host PUBLIC strata_gpu_metal ggml", CMAKE)

    def test_ds4_sources_exist_and_have_one_owner(self):
        shared = names_in_glob("STRATA_METAL_ENGINE_SOURCES", "src/engine")
        self.assertNotIn("stubs_ds4", shared)
        self.assertIn("stubs_0237", shared)
        self.assertEqual(CMAKE.count("set(STRATA_DS4_SOURCES"), 1)
        sources = re.search(r"set\(STRATA_DS4_SOURCES\s+([^)]+)\)", CMAKE).group(1).split()
        self.assertEqual(len(sources), len(set(sources)))
        metal = set()
        for source in sources:
            if source.startswith("${DS4_METAL}/"):
                path = HOST / source.split("/", 1)[1]
                metal.add(path.stem)
            else:
                self.assertTrue(source.startswith("${DS4}/"), source)
                path = ENGINE / "src/dsv41" / source.split("/", 1)[1]
            self.assertTrue(path.is_file(), path)
        self.assertEqual(metal, {"ds4_ctx", "ds4_finish", "ds4_host", "ds4_vision_metal", "exl3_legacy_stub"})
        self.assertTrue(metal.isdisjoint(shared))
        for runtime in ("ds4_rt_mm", "ds4_rt_gpu"):
            self.assertEqual(CMAKE.count(f"$<TARGET_OBJECTS:{runtime}>"), 1)
        self.assertIn('STRATA_METAL_ENGINE_KERNELS_DEFAULT="${CMAKE_CURRENT_SOURCE_DIR}/src/engine/msl"', CMAKE)
        self.assertIn("native_qsa_indexer_defaults.cpp", CMAKE)

    def test_runtime_preprocessor_blocks_balance(self):
        stack = []
        for number, line in enumerate((ROOT / "src/mtl_rt.mm").read_text(encoding="utf-8").splitlines(), 1):
            match = re.match(r"^\s*#\s*(if|ifdef|ifndef|elif|else|endif)\b", line)
            if not match:
                continue
            op = match.group(1)
            if op.startswith("if"):
                stack.append(False)
            else:
                self.assertTrue(stack, number)
                if op == "endif":
                    stack.pop()
                else:
                    self.assertFalse(stack[-1], number)
                    stack[-1] = op == "else"
        self.assertEqual(stack, [])

    def test_vision_uses_the_packaged_shaders_and_checks_each_tensor_tile(self):
        source = (HOST / "ds4_vision_metal.cpp").read_text(encoding="utf-8")
        for filename, kernels in (("ds4_vision.metal", ("dv_bf16_gemm",)),
                                  ("ds4_vision_mpp.metal", ("vis_mpp_k_f32_64_64", "vis_mpp_k_f32_128_64"))):
            self.assertIn(f'engine_msl("{filename}")', source)
            shader = (ROOT / "src/engine/msl" / filename).read_text(encoding="utf-8")
            for kernel in kernels:
                self.assertIn(f'"{kernel}"', source)
                self.assertIn(kernel, shader)
        self.assertIn("choice.enabled = mpp_selftest(", source)
        self.assertIn("DS4_VISION_FORCE_MPP_FAIL", source)
        self.assertIn("DS4_VISION_NO_MPP", source)


if __name__ == "__main__":
    unittest.main()
