Import("env")
import json
import os

project_dir = env.subst("$PROJECT_DIR")
extensions_dir = os.path.join(project_dir, "extensions")
manifest_path = os.path.join(project_dir, "local_modules.json")


def is_disabled():
    for flag in env.GetProjectOption("build_flags", []):
        if "DISABLE_EXTERNAL_MODULES" in str(flag):
            return True
    for item in env.get("CPPDEFINES", []):
        if item == "DISABLE_EXTERNAL_MODULES":
            return True
        if isinstance(item, (list, tuple)) and len(item) > 0 and item[0] == "DISABLE_EXTERNAL_MODULES":
            return True
    return False


def discover_module_dirs():
    dirs = []
    if os.path.isdir(extensions_dir):
        for entry in sorted(os.listdir(extensions_dir)):
            full = os.path.join(extensions_dir, entry)
            if os.path.isdir(full):
                dirs.append(full)

    if os.path.isfile(manifest_path):
        try:
            with open(manifest_path, "r", encoding="utf-8") as f:
                cfg = json.load(f)
            if cfg.get("enabled", True):
                for rel in cfg.get("modules", []):
                    full = rel if os.path.isabs(rel) else os.path.join(project_dir, rel)
                    if os.path.isdir(full) and full not in dirs:
                        dirs.append(full)
        except Exception as exc:
            print(f"[EyudiOS] Warning: failed to parse local_modules.json: {exc}")
    return dirs


def collect_files(root_dirs):
    result = []
    for root_dir in root_dirs:
        if not os.path.isdir(root_dir):
            continue
        for dp, _, files in os.walk(root_dir):
            for name in files:
                if name.endswith((".c", ".cpp", ".cc", ".cxx", ".h", ".hpp")):
                    result.append(os.path.join(dp, name))
    return result


def has_sources(src_dir):
    if not os.path.isdir(src_dir):
        return False
    for _, _, files in os.walk(src_dir):
        for name in files:
            if name.endswith((".c", ".cpp", ".cc", ".cxx")):
                return True
    return False


if not is_disabled():
    active_modules = []
    for mod_root in discover_module_dirs():
        mod_inc = os.path.join(mod_root, "include")
        mod_src = os.path.join(mod_root, "src")
        if has_sources(mod_src):
            active_modules.append((os.path.basename(mod_root), mod_inc, mod_src))

    if active_modules:
        inc_paths = [inc for _, inc, _ in active_modules if os.path.isdir(inc)]
        if inc_paths:
            env.Append(CPPPATH=inc_paths)

        orig_configure = env.ConfigureProjectLibBuilder

        def _configure_with_extensions(_env, *args, **kwargs):
            plb = orig_configure(*args, **kwargs)
            if inc_paths:
                plb.env.AppendUnique(CPPPATH=inc_paths)

            orig_get_search_files = plb.get_search_files
            extra_files = collect_files(
                [p for _, inc, src in active_modules for p in (src, inc)]
            )

            def _get_search_files_with_extensions():
                return orig_get_search_files() + extra_files

            plb.get_search_files = _get_search_files_with_extensions
            plb.search_deps_recursive()

            orig_build = plb.build

            def _build_with_extensions(*b_args, **b_kwargs):
                libs = orig_build(*b_args, **b_kwargs)
                for mod_name, _, mod_src in active_modules:
                    plb.env.BuildSources(
                        os.path.join("$BUILD_DIR", "ext_" + mod_name),
                        mod_src,
                    )
                return libs

            plb.build = _build_with_extensions
            return plb

        env.AddMethod(_configure_with_extensions, "ConfigureProjectLibBuilder")
