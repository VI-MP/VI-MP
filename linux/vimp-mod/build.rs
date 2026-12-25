//! Compiles the C++ (compat/ stand-ins and port/: the start, the script, the ghost peds and the link to the helper)
//! into one archive linked whole into the cdylib only. Flags are the ones PengVIn's Kerosene
//! port was tested with in the title.
use std::path::{Path, PathBuf};

fn cli_version() -> String {
    let toml = std::fs::read_to_string("../../cli/Cargo.toml").expect("cli/Cargo.toml");
    toml.lines()
        .find_map(|l| l.strip_prefix("version = \"")?.split('"').next().map(String::from))
        .expect("version in cli/Cargo.toml")
}

const LUA_PUBLIC: [&str; 16] = [
    "LUA_USE_LONGJMP",
    "LUA_COMPAT_MATHLIB",
    "LUA_SANDBOX",
    "LUA_C99_MATHLIB",
    "GRIT_POWER_COMPOUND",
    "GRIT_POWER_INTABLE",
    "GRIT_POWER_TABINIT",
    "GRIT_POWER_SAFENAV",
    "GRIT_POWER_CCOMMENT",
    "GRIT_POWER_DEFER_OLD",
    "GRIT_POWER_JOAAT",
    "GRIT_POWER_EACH",
    "GRIT_POWER_WOW",
    "GRIT_POWER_CHRONO",
    "GRIT_COMPAT_IPAIRS",
    "GRIT_POWER_BLOB",
];

const EMBEDDED: [(&str, &str, &str); 7] = [
    ("../../server/src/prelude.lua", "prelude_lua", "kPreludeLua"),
    ("../../server/src/prelude_compat.lua", "prelude_compat_lua", "kPreludeCompatLua"),
    ("../../server/src/prelude_runtimes.lua", "prelude_runtimes_lua", "kPreludeRuntimesLua"),
    ("../../server/src/profiler.html", "profiler_html", "kProfilerHtml"),
    ("../../server/src/js_api.js", "js_api_js", "kJsApi"),
    ("../../client/js_client.js", "js_client_js", "kJsClient"),
    ("../../client/joincard.html", "joincard_html", "kJoinCardHtml"),
];

fn embed(out: &Path) {
    let folder = out.join("gen");
    std::fs::create_dir_all(&folder).expect("gen folder");
    for (src, name, var) in EMBEDDED {
        println!("cargo::rerun-if-changed={src}");
        let text = std::fs::read_to_string(src).unwrap_or_else(|e| panic!("{src}: {e}"));
        let header = format!("#pragma once\nstatic const char {var}[] = R\"VIMPLUA({text})VIMPLUA\";\n");
        std::fs::write(folder.join(format!("{name}.h")), header).expect("generated header");
    }
}

fn sources(dir: &str) -> Vec<PathBuf> {
    let mut files: Vec<PathBuf> = std::fs::read_dir(dir)
        .unwrap_or_else(|e| panic!("{dir}: {e}"))
        .map(|entry| entry.expect("a readable folder").path())
        .filter(|path| path.extension().is_some_and(|ext| ext == "cpp"))
        .collect();
    files.sort();
    files
}

fn build(root: &Path) -> cc::Build {
    let mut b = cc::Build::new();
    b.cpp(true)
        .std("c++17")
        .opt_level(2)
        .debug(false)
        .cargo_metadata(false)
        .include("compat/include")
        .include("sdk/vicehook/inc")
        .include("../core")
        .include("port")
        .include("../../client")
        .include("../../third_party/stb")
        .include("vendor/pengvin-mod/include")
        .include("../../third_party/cfxlua")
        .define("PENGVIN_NATIVE", "1")
        .define("VIMP_VERSION_STR", format!("\"{}\"", cli_version()).as_str())
        .flag("-g1")
        .flag("-fno-omit-frame-pointer")
        .flag("-fno-gnu-unique")
        .flag("-maccumulate-outgoing-args")
        .flag(format!("-ffile-prefix-map={}=.", root.display()));
    let opus = std::process::Command::new("pkg-config").args(["--cflags-only-I", "opus"]).output();
    match opus {
        Ok(o) if o.status.success() => {
            for flag in String::from_utf8_lossy(&o.stdout).split_whitespace() {
                if let Some(dir) = flag.strip_prefix("-I") {
                    b.include(dir);
                }
            }
        }
        _ => println!("cargo::warning=pkg-config could not find opus: install libopus-dev"),
    }
    b
}

fn main() {
    let root = PathBuf::from(std::env::var_os("CARGO_MANIFEST_DIR").expect("cargo sets the manifest folder"));
    for dir in ["compat", "port", "stream", "../core", "sdk", "../../assets/fonts", "../../client/third_party/vise_vfs"] {
        println!("cargo::rerun-if-changed={dir}");
    }
    for var in ["CXX", "CXXFLAGS"] {
        println!("cargo::rerun-if-env-changed={var}");
    }
    let out = PathBuf::from(std::env::var_os("OUT_DIR").expect("cargo sets OUT_DIR"));
    embed(&out);
    let compiler = build(&root).get_compiler();
    assert!(compiler.is_like_gnu(), "build with GCC: set CXX to g++ ({} is not GCC)", compiler.path().display());
    let mut lua = build(&root);
    lua.include("../../third_party/cfxlua/libs/glm").flag("-fPIC").flag("-w");
    for d in LUA_PUBLIC {
        lua.define(d, None);
    }
    for d in ["MAKE_LIB", "GLM_ENABLE_EXPERIMENTAL", "GLM_FORCE_INLINE", "GLM_FORCE_Z_UP", "GLM_FORCE_DEFAULT_ALIGNED_GENTYPES"] {
        lua.define(d, None);
    }
    lua.file("../../third_party/cfxlua/cfxlua_c.cpp").compile("cfxlua");
    for dir in ["../../client", "../core", "../cs"] {
        println!("cargo::rerun-if-changed={dir}");
    }
    let mut stream = build(&root);
    stream
        .std("c++20")
        .define("VIMP_PENGVIN", None)
        .include("../../client/third_party/vise_vfs")
        .include("../../client/third_party/vise_vfs/include")
        .flag("-fPIC")
        .flag("-Wno-unused-parameter")
        .files(sources("stream"))
        .file("../../client/third_party/vise_vfs/stream_hook.cpp")
        .compile("vimp_stream");
    let mut cs = build(&root);
    cs.std("c++20").define("VIMP_CSHARP", None).flag("-fPIC").file("../core/cs_linux.cpp").compile("vimp_cs");
    let mut main = build(&root);
    main.define("VIMP_CSHARP", None);
    main.std("c++20").flag("-fno-char8_t");
    main.include(out.join("gen")).include("../js").define("VIMP_JS", None);
    for d in LUA_PUBLIC {
        main.define(d, None);
    }
    main.flag("-Wno-unused-parameter")
        .flag("-Wno-missing-field-initializers")
        .flag("-Wno-class-memaccess")
        .define("VIMP_FONT_DIR", format!("\"{}\"", root.join("../../assets/fonts").canonicalize().expect("assets/fonts").display()).as_str())
        .files(sources("compat"))
        .files(sources("port"))
        .files(["../core/raster.cpp", "../core/text.cpp", "../core/ui_render.cpp", "../core/clipboard.cpp"])
        .files(["../../client/vimp.cpp", "../../client/trace.cpp", "../../client/native_prompts.cpp", "../../client/native_interactions.cpp", "../../client/voice.cpp"])
        .files(["../../client/scripts.cpp", "../../client/script_sandbox.cpp"])
        .files(["../../client/map_hooks.cpp", "../../client/map_tooltip.cpp", "../../client/native_blip_names.cpp",
            "../../client/map_text.cpp", "../../client/map_tint.cpp", "../../client/map_heap.cpp", "../../client/map_categories.cpp",
            "../../client/third_party/vise_map/map_rows.cpp"])
        .define("VIMP_RELAY_TRANSPORT", "1")
        .define("VIMP_COMMIT", "\"linux\"")
        .flag("-fPIC")
        .compile("vimp_cpp");
    let archive = out.join("libvimp_cpp.a");
    let lua_archive = out.join("libcfxlua.a");
    let stream_archive = out.join("libvimp_stream.a");
    let cs_archive = out.join("libvimp_cs.a");
    for arg in [
        "-Wl,--whole-archive".to_owned(),
        archive.display().to_string(),
        lua_archive.display().to_string(),
        stream_archive.display().to_string(),
        cs_archive.display().to_string(),
        "-Wl,--no-whole-archive".to_owned(),
        "-lstdc++".to_owned(),
        "-lm".to_owned(),
        "-Wl,-z,defs".to_owned(),
    ] {
        println!("cargo::rustc-cdylib-link-arg={arg}");
    }
}
