//! Checks the OpenTMF shader pack of TMVS (opentmf/tmvs-look) without OpenTMF.
//!
//!   tmvs-wgsl-check validate <pack dir>
//!       every pass: the host prelude (OpenTMF docs/PLUGIN-API.md 8.3, our copy in prelude.wgsl) + the pass's WGSL,
//!       parsed and validated with naga 31 (the version OpenTMF uses), entry point present, nothing the host refuses
//!       (storage buffers, storage textures, atomics).
//!   tmvs-wgsl-check run <pack dir> <input dir> <out.png> [--look <file.ini>] [--set Key=Value ...] [--mood 0..3]
//!       [--tmvs-linear] [--input-scale k] [--lut file.cube] [--frame-mode 0..4] [--focus m] [--photo] [--dump <target> <file.png>]
//!       runs the pack's passes as the host would (hdr slot, the host's step 3 as clamp only, after-scene slot) on
//!       <input dir>/color.png (the game's image), depth.r32 (reversed Z, 0 = sky) and frame.json
//!       (tools/opentmf/tmcap.py export), --focus as the host's `focus` input (0: the pack measures), --photo as frame.mode.w 1, headless with wgpu 31, and writes the finished frame.
//!   tmvs-wgsl-check compare <a> <b> [--diff out.png] [--crop x,y,w,h]
//!       mean absolute difference (0..255), RMSE, PSNR, 99th percentile and share of pixels off by more than
//!       4 and 16 steps, over RGB.
use serde_json::Value;
use std::collections::HashMap;
use std::path::{Path, PathBuf};

const PRELUDE: &str = include_str!("prelude.wgsl");

// Full-screen triangle; VsOut comes from the prelude.
const VERTEX: &str = r#"
@vertex
fn tmvs_check_vs(@builtin(vertex_index) i: u32) -> VsOut {
    let xy = vec2<f32>(f32((i << 1u) & 2u), f32(i & 2u));
    var o: VsOut;
    o.pos = vec4<f32>(xy * 2.0 - 1.0, 0.0, 1.0);
    o.uv = vec2<f32>(xy.x, 1.0 - xy.y);
    return o;
}
"#;

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let result = match args.first().map(String::as_str) {
        Some("validate") if args.len() >= 2 => validate(Path::new(&args[1])),
        Some("run") if args.len() >= 4 => run(&args[1..]),
        Some("compare") if args.len() >= 3 => compare(&args[1..]),
        _ => Err("usage: tmvs-wgsl-check validate <pack> | run <pack> <input dir> <out.png> [...] | compare <a> <b> [...]".into()),
    };
    if let Err(e) = result {
        eprintln!("error: {e}");
        std::process::exit(1);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Manifest and the generated prelude
// ---------------------------------------------------------------------------------------------------------------

struct Param {
    name: String,
    kind: String,
    default: Value,
}

struct Pack {
    dir: PathBuf,
    manifest: Value,
    params: Vec<Param>,
}

fn load_pack(dir: &Path) -> Result<Pack, String> {
    let text = std::fs::read_to_string(dir.join("plugin.json")).map_err(|e| format!("plugin.json: {e}"))?;
    let manifest: Value = serde_json::from_str(&text).map_err(|e| format!("plugin.json: {e}"))?;
    let shader = &manifest["shader"];
    if !shader.is_object() {
        return Err("plugin.json has no shader section".into());
    }
    let mut params = Vec::new();
    for p in shader["params"].as_array().cloned().unwrap_or_default() {
        params.push(Param {
            name: p["name"].as_str().ok_or("param without name")?.to_string(),
            kind: p["type"].as_str().ok_or("param without type")?.to_string(),
            default: p["default"].clone(),
        });
    }
    Ok(Pack { dir: dir.to_path_buf(), manifest, params })
}

fn wgsl_type(kind: &str) -> Result<&'static str, String> {
    Ok(match kind {
        "bool" | "int" | "enum" | "lut" => "i32",
        "float" => "f32",
        "color" | "vec4" => "vec4<f32>",
        other => return Err(format!("unknown param type {other}")),
    })
}

/// struct Params as the host generates it (one field per param in list order) and each field's byte offset under
/// WGSL's uniform layout (scalars 4, vec4 16), plus the struct's size.
fn params_layout(pack: &Pack) -> Result<(String, Vec<usize>, usize), String> {
    let mut src = String::from("struct Params {\n");
    let mut offsets = Vec::new();
    let mut off = 0usize;
    for p in &pack.params {
        let ty = wgsl_type(&p.kind)?;
        let align = if ty == "vec4<f32>" { 16 } else { 4 };
        off = off.div_ceil(align) * align;
        offsets.push(off);
        off += if ty == "vec4<f32>" { 16 } else { 4 };
        src.push_str(&format!("    {}: {},\n", p.name, ty));
    }
    if pack.params.is_empty() {
        src.push_str("    unused: f32,\n");
        off = 4;
    }
    src.push_str("}\n");
    Ok((src, offsets, off.div_ceil(16) * 16))
}

fn module_source(pack: &Pack, shader_file: &str) -> Result<String, String> {
    let (params, _, _) = params_layout(pack)?;
    let body = std::fs::read_to_string(pack.dir.join(shader_file)).map_err(|e| format!("{shader_file}: {e}"))?;
    Ok(format!("{}\n{}\n{}\n{}", PRELUDE.replace("//PARAMS//", &params), VERTEX, body, ""))
}

/// The pack's shader passes (host steps such as `{ "host": "taa" }` are the host's, OpenTMF PLUGIN-API 8.6 at 5ea3caf).
fn passes(pack: &Pack) -> Vec<Value> {
    pack.manifest["shader"]["passes"].as_array().cloned().unwrap_or_default().into_iter().filter(|p| p.get("host").is_none()).collect()
}

/// Host steps with their own targets: with the step off (this runner has no TAA) the host lets every pass read the
/// output target as the input target. Output name -> input name.
fn host_step_aliases(pack: &Pack) -> HashMap<String, String> {
    let mut m = HashMap::new();
    for p in pack.manifest["shader"]["passes"].as_array().cloned().unwrap_or_default() {
        if p.get("host").is_some() {
            if let (Some(i), Some(o)) = (p["input"].as_str(), p["output"].as_str()) {
                m.insert(o.to_string(), i.to_string());
            }
        }
    }
    m
}

// ---------------------------------------------------------------------------------------------------------------
// validate
// ---------------------------------------------------------------------------------------------------------------

fn validate(dir: &Path) -> Result<(), String> {
    let pack = load_pack(dir)?;
    let mut failed = 0;
    let mut checked: HashMap<String, ()> = HashMap::new();
    for pass in passes(&pack) {
        let name = pass["name"].as_str().unwrap_or("?");
        let file = pass["shader"].as_str().ok_or(format!("pass {name}: no shader"))?;
        let entry = pass["entry"].as_str().unwrap_or("fs_main");
        let src = module_source(&pack, file)?;
        let module = match naga::front::wgsl::parse_str(&src) {
            Ok(m) => m,
            Err(e) => {
                eprintln!("FAIL {name} ({file}): {}", e.emit_to_string(&src));
                failed += 1;
                continue;
            }
        };
        let mut v = naga::valid::Validator::new(naga::valid::ValidationFlags::all(), naga::valid::Capabilities::empty());
        if let Err(e) = v.validate(&module) {
            eprintln!("FAIL {name} ({file}): {}", e.emit_to_string(&src));
            failed += 1;
            continue;
        }
        let mut problems = Vec::new();
        if !module.entry_points.iter().any(|ep| ep.name == entry && ep.stage == naga::ShaderStage::Fragment) {
            problems.push(format!("no fragment entry point {entry}"));
        }
        for (_, g) in module.global_variables.iter() {
            if matches!(g.space, naga::AddressSpace::Storage { .. }) {
                problems.push(format!("storage buffer {}", g.name.as_deref().unwrap_or("?")));
            }
            if let naga::TypeInner::Image { class: naga::ImageClass::Storage { .. }, .. } = module.types[g.ty].inner {
                problems.push(format!("storage texture {}", g.name.as_deref().unwrap_or("?")));
            }
            if let Some(b) = &g.binding {
                if b.group > 1 {
                    problems.push(format!("binding in group {}", b.group));
                }
            }
        }
        for (_, t) in module.types.iter() {
            if matches!(t.inner, naga::TypeInner::Atomic(_)) {
                problems.push("atomics".into());
            }
        }
        // The pass's inputs against the shader's group(1) bindings: one input per binding, in order.
        let inputs = pass["inputs"].as_array().map(|a| a.len()).unwrap_or(0);
        let max_binding = module
            .global_variables
            .iter()
            .filter_map(|(_, g)| g.binding.as_ref().filter(|b| b.group == 1).map(|b| b.binding as usize + 1))
            .max()
            .unwrap_or(0);
        if max_binding > inputs {
            problems.push(format!("the shader binds {max_binding} inputs at group(1), the pass lists {inputs}"));
        }
        // Depth and r32float targets are bound unfiltered by the host (the shared sampler is linear): reading one with
        // textureSample* fails when the host builds the pipeline, textureLoad is the way.
        let target_format = |n: &str| -> Option<String> {
            pack.manifest["shader"]["targets"].as_array()?.iter().find(|t| t["name"] == n).map(|t| t["format"].as_str().unwrap_or("rgba16float").to_string())
        };
        let input_names: Vec<String> = pass["inputs"].as_array().cloned().unwrap_or_default().iter().map(|i| i.as_str().unwrap_or("").to_string()).collect();
        let mut sampled: Vec<u32> = Vec::new();
        for f in module.functions.iter().map(|(_, f)| f).chain(module.entry_points.iter().map(|e| &e.function)) {
            for (_, ex) in f.expressions.iter() {
                if let naga::Expression::ImageSample { image, .. } = ex {
                    if let naga::Expression::GlobalVariable(h) = f.expressions[*image] {
                        if let Some(b) = &module.global_variables[h].binding {
                            if b.group == 1 {
                                sampled.push(b.binding);
                            }
                        }
                    }
                }
            }
        }
        for k in sampled {
            if let Some(n) = input_names.get(k as usize) {
                let unfiltered = n == "depth" || n == "focus" || target_format(n).as_deref() == Some("r32float");
                if unfiltered {
                    problems.push(format!("input {k} ({n}) is r32float/depth, bound unfiltered, but the shader samples it (use textureLoad)"));
                }
            }
        }
        if target_format("focus").is_some() {
            problems.push("a target is called focus, which is the host's input".into());
        }
        // A persistent target: only r32float, and read at most as 1x1 (textureLoad at 0,0).
        for t in pack.manifest["shader"]["targets"].as_array().cloned().unwrap_or_default() {
            if t["persistent"].as_bool().unwrap_or(false) && t["format"] != "r32float" {
                problems.push(format!("persistent target {} is not r32float", t["name"]));
            }
        }
        if problems.is_empty() {
            let key = format!("{file}:{entry}");
            if checked.insert(key, ()).is_none() {
                println!("ok   {name:<16} {file} {entry}");
            } else {
                println!("ok   {name:<16} (same module)");
            }
        } else {
            eprintln!("FAIL {name} ({file}): {}", problems.join("; "));
            failed += 1;
        }
    }
    if failed > 0 {
        return Err(format!("{failed} pass(es) failed"));
    }
    println!("all {} passes valid (naga {})", passes(&pack).len(), "31");
    Ok(())
}

// ---------------------------------------------------------------------------------------------------------------
// run
// ---------------------------------------------------------------------------------------------------------------

/// Param values: defaults, then a look (.ini, `Key=Value` in any section), then --set.
fn param_values(pack: &Pack, look: Option<&Path>, sets: &[(String, String)]) -> Result<HashMap<String, String>, String> {
    let mut v: HashMap<String, String> = HashMap::new();
    for p in &pack.params {
        let s = match &p.default {
            Value::Bool(b) => (if *b { "1" } else { "0" }).to_string(),
            Value::Number(n) => n.to_string(),
            Value::Array(a) => a.iter().map(|x| x.as_f64().unwrap_or(0.0).to_string()).collect::<Vec<_>>().join(","),
            other => other.to_string(),
        };
        v.insert(p.name.to_lowercase(), s);
    }
    if let Some(look) = look {
        let text = std::fs::read_to_string(look).map_err(|e| format!("{}: {e}", look.display()))?;
        for line in text.lines() {
            let line = line.trim();
            if line.starts_with(';') || line.starts_with('[') {
                continue;
            }
            if let Some((k, val)) = line.split_once('=') {
                let k = k.trim().to_lowercase();
                if v.contains_key(&k) {
                    v.insert(k, val.trim().to_string());
                }
            }
        }
    }
    for (k, val) in sets {
        let k = k.to_lowercase();
        if !v.contains_key(&k) {
            return Err(format!("--set {k}: not a param of the pack"));
        }
        v.insert(k, val.clone());
    }
    Ok(v)
}

fn params_bytes(pack: &Pack, values: &HashMap<String, String>) -> Result<Vec<u8>, String> {
    let (_, offsets, size) = params_layout(pack)?;
    let mut buf = vec![0u8; size];
    for (p, off) in pack.params.iter().zip(offsets) {
        let s = &values[&p.name.to_lowercase()];
        match wgsl_type(&p.kind)? {
            "i32" => {
                let x: i32 = s.parse::<f64>().map_err(|_| format!("{}: {s}", p.name))? as i32;
                buf[off..off + 4].copy_from_slice(&x.to_le_bytes());
            }
            "f32" => {
                let x: f32 = s.parse().map_err(|_| format!("{}: {s}", p.name))?;
                buf[off..off + 4].copy_from_slice(&x.to_le_bytes());
            }
            _ => {
                let parts: Vec<f32> = s.split([',', ';']).filter_map(|x| x.trim().parse().ok()).collect();
                for k in 0..4 {
                    let x = *parts.get(k).unwrap_or(&1.0);
                    buf[off + 4 * k..off + 4 * k + 4].copy_from_slice(&x.to_le_bytes());
                }
            }
        }
    }
    Ok(buf)
}

struct Gpu {
    device: wgpu::Device,
    queue: wgpu::Queue,
}

fn gpu() -> Result<Gpu, String> {
    let inst = wgpu::Instance::new(wgpu::InstanceDescriptor::new_without_display_handle());
    let adapter = pollster::block_on(inst.request_adapter(&wgpu::RequestAdapterOptions {
        power_preference: wgpu::PowerPreference::HighPerformance,
        ..Default::default()
    }))
    .map_err(|e| format!("no adapter: {e}"))?;
    eprintln!("adapter: {} ({:?})", adapter.get_info().name, adapter.get_info().backend);
    let (device, queue) =
        pollster::block_on(adapter.request_device(&wgpu::DeviceDescriptor::default())).map_err(|e| format!("device: {e}"))?;
    Ok(Gpu { device, queue })
}

struct Tex {
    tex: wgpu::Texture,
    view: wgpu::TextureView,
    format: wgpu::TextureFormat,
    w: u32,
    h: u32,
}

fn make_tex(g: &Gpu, label: &str, w: u32, h: u32, format: wgpu::TextureFormat) -> Tex {
    let tex = g.device.create_texture(&wgpu::TextureDescriptor {
        label: Some(label),
        size: wgpu::Extent3d { width: w, height: h, depth_or_array_layers: 1 },
        mip_level_count: 1,
        sample_count: 1,
        dimension: wgpu::TextureDimension::D2,
        format,
        usage: wgpu::TextureUsages::RENDER_ATTACHMENT
            | wgpu::TextureUsages::TEXTURE_BINDING
            | wgpu::TextureUsages::COPY_SRC
            | wgpu::TextureUsages::COPY_DST,
        view_formats: &[],
        texture_binding_view_dimension: None,
    });
    let view = tex.create_view(&Default::default());
    Tex { tex, view, format, w, h }
}

fn target_format(s: &str) -> Result<wgpu::TextureFormat, String> {
    Ok(match s {
        "rgba8unorm" => wgpu::TextureFormat::Rgba8Unorm,
        "rgba16float" => wgpu::TextureFormat::Rgba16Float,
        "r16float" => wgpu::TextureFormat::R16Float,
        "r32float" => wgpu::TextureFormat::R32Float,
        "rg16float" => wgpu::TextureFormat::Rg16Float,
        other => return Err(format!("target format {other}")),
    })
}

fn filterable(f: wgpu::TextureFormat) -> bool {
    !matches!(f, wgpu::TextureFormat::R32Float)
}

fn f16_bits(x: f32) -> u16 {
    let b = x.to_bits();
    let sign = ((b >> 16) & 0x8000) as u16;
    let exp = ((b >> 23) & 0xff) as i32 - 127 + 15;
    let man = b & 0x7f_ffff;
    if exp <= 0 {
        if exp < -10 {
            return sign;
        }
        let m = (man | 0x80_0000) >> (1 - exp);
        return sign | ((m + 0x1000) >> 13) as u16;
    }
    if exp >= 31 {
        return sign | 0x7c00;
    }
    let v = ((exp as u32) << 10) | (man >> 13);
    let round = (man >> 12) & 1;
    sign | (v + round) as u16
}

/// A .cube file (LUT_3D_SIZE N, red fastest) as an Rgba16Float 3D texture.
fn load_cube(g: &Gpu, path: &Path) -> Result<(wgpu::Texture, wgpu::TextureView), String> {
    let text = std::fs::read_to_string(path).map_err(|e| format!("{}: {e}", path.display()))?;
    let mut n = 0usize;
    let mut data: Vec<[f32; 3]> = Vec::new();
    for line in text.lines() {
        let line = line.trim();
        if line.is_empty() || line.starts_with('#') {
            continue;
        }
        if let Some(rest) = line.strip_prefix("LUT_3D_SIZE") {
            n = rest.trim().parse().map_err(|_| "LUT_3D_SIZE")?;
            continue;
        }
        let nums: Vec<f32> = line.split_whitespace().filter_map(|x| x.parse().ok()).collect();
        if nums.len() == 3 && line.chars().next().is_some_and(|c| c.is_ascii_digit() || c == '-' || c == '.') {
            data.push([nums[0], nums[1], nums[2]]);
        }
    }
    if !(2..=64).contains(&n) || data.len() != n * n * n {
        return Err(format!("{}: LUT_3D_SIZE {n}, {} entries", path.display(), data.len()));
    }
    let mut bytes = Vec::with_capacity(n * n * n * 8);
    for c in &data {
        for x in [c[0], c[1], c[2], 1.0] {
            bytes.extend_from_slice(&f16_bits(x).to_le_bytes());
        }
    }
    let n = n as u32;
    let tex = g.device.create_texture(&wgpu::TextureDescriptor {
        label: Some("lut"),
        size: wgpu::Extent3d { width: n, height: n, depth_or_array_layers: n },
        mip_level_count: 1,
        sample_count: 1,
        dimension: wgpu::TextureDimension::D3,
        format: wgpu::TextureFormat::Rgba16Float,
        usage: wgpu::TextureUsages::TEXTURE_BINDING | wgpu::TextureUsages::COPY_DST,
        view_formats: &[],
        texture_binding_view_dimension: None,
    });
    g.queue.write_texture(
        wgpu::TexelCopyTextureInfo { texture: &tex, mip_level: 0, origin: wgpu::Origin3d::ZERO, aspect: wgpu::TextureAspect::All },
        &bytes,
        wgpu::TexelCopyBufferLayout { offset: 0, bytes_per_row: Some(n * 8), rows_per_image: Some(n) },
        wgpu::Extent3d { width: n, height: n, depth_or_array_layers: n },
    );
    let view = tex.create_view(&Default::default());
    Ok((tex, view))
}

fn uniform(g: &Gpu, bytes: &[u8]) -> wgpu::Buffer {
    let buf = g.device.create_buffer(&wgpu::BufferDescriptor {
        label: None,
        size: bytes.len() as u64,
        usage: wgpu::BufferUsages::UNIFORM | wgpu::BufferUsages::COPY_DST,
        mapped_at_creation: false,
    });
    g.queue.write_buffer(&buf, 0, bytes);
    buf
}

fn read_back(g: &Gpu, t: &Tex) -> Vec<u8> {
    let bpp = match t.format {
        wgpu::TextureFormat::Rgba8Unorm => 4,
        _ => panic!("read_back: rgba8 only"),
    };
    let row = (t.w * bpp).div_ceil(256) * 256;
    let buf = g.device.create_buffer(&wgpu::BufferDescriptor {
        label: None,
        size: (row * t.h) as u64,
        usage: wgpu::BufferUsages::COPY_DST | wgpu::BufferUsages::MAP_READ,
        mapped_at_creation: false,
    });
    let mut enc = g.device.create_command_encoder(&Default::default());
    enc.copy_texture_to_buffer(
        wgpu::TexelCopyTextureInfo { texture: &t.tex, mip_level: 0, origin: wgpu::Origin3d::ZERO, aspect: wgpu::TextureAspect::All },
        wgpu::TexelCopyBufferInfo { buffer: &buf, layout: wgpu::TexelCopyBufferLayout { offset: 0, bytes_per_row: Some(row), rows_per_image: Some(t.h) } },
        wgpu::Extent3d { width: t.w, height: t.h, depth_or_array_layers: 1 },
    );
    g.queue.submit(Some(enc.finish()));
    buf.slice(..).map_async(wgpu::MapMode::Read, |_| {});
    g.device.poll(wgpu::PollType::wait_indefinitely()).unwrap();
    let mapped = buf.slice(..).get_mapped_range().expect("mapped range").to_vec();
    buf.unmap();
    let mut out = Vec::with_capacity((t.w * t.h * 4) as usize);
    for y in 0..t.h {
        let s = (y * row) as usize;
        out.extend_from_slice(&mapped[s..s + (t.w * 4) as usize]);
    }
    out
}

/// A pass of the tool itself (input linearisation, debug view, the final sRGB encode): one texture in, group 0 as
/// the pack's.
const TOOL_PASSES: &str = r#"
@group(1) @binding(0) var tool_src: texture_2d<f32>;
fn tool_srgb_decode(c: vec3<f32>) -> vec3<f32> {
    let x = max(c, vec3<f32>(0.0));
    return select(pow((x + 0.055) / 1.055, vec3<f32>(2.4)), x / 12.92, x <= vec3<f32>(0.04045));
}
fn tool_srgb_encode(c: vec3<f32>) -> vec3<f32> {
    let x = clamp(c, vec3<f32>(0.0), vec3<f32>(1.0));
    return select(1.055 * pow(x, vec3<f32>(1.0 / 2.4)) - 0.055, x * 12.92, x <= vec3<f32>(0.0031308));
}
// The host's step 1 without the improved look: the original's 8-bit frame, linearised.
@fragment fn tool_linear(in: VsOut) -> @location(0) vec4<f32> {
    return vec4<f32>(tool_srgb_decode(textureLoad(tool_src, vec2<i32>(in.pos.xy), 0).rgb) * TOOL_INPUT_SCALE, 1.0);
}
// The same with TMVS' polynomial (toLinear in tmvs.hlsl), for comparisons with the mod's own passes.
@fragment fn tool_linear_tmvs(in: VsOut) -> @location(0) vec4<f32> {
    let c = textureLoad(tool_src, vec2<i32>(in.pos.xy), 0).rgb;
    return vec4<f32>(c * (c * (c * 0.305306011 + 0.682171111) + 0.012522878) * TOOL_INPUT_SCALE, 1.0);
}
// The host's step 3 when the pack does the tone curve: clamp. Then the swapchain's sRGB encode.
@fragment fn tool_encode(in: VsOut) -> @location(0) vec4<f32> {
    return vec4<f32>(tool_srgb_encode(textureLoad(tool_src, vec2<i32>(in.pos.xy), 0).rgb), 1.0);
}
// A target as it is (sRGB-encoded when linear light), for --dump.
@fragment fn tool_dump(in: VsOut) -> @location(0) vec4<f32> {
    let uv = in.uv;
    let c = textureSampleLevel(tool_src, samp, uv, 0.0);
    return vec4<f32>(tool_srgb_encode(c.rgb), 1.0);
}
"#;

fn run(args: &[String]) -> Result<(), String> {
    let pack = load_pack(Path::new(&args[0]))?;
    let input = PathBuf::from(&args[1]);
    let out = PathBuf::from(&args[2]);
    let mut look = None;
    let mut sets = Vec::new();
    let mut mood = 1.0f32;
    let mut tmvs_linear = false;
    let mut dumps: Vec<(String, PathBuf)> = Vec::new();
    let mut lut_override: Option<PathBuf> = None;
    let mut input_scale = 1.0f32;
    let mut frame_mode = 0.0f32;
    let mut focus_m = 0.0f32;
    let mut photo = 0.0f32;
    let mut i = 3;
    while i < args.len() {
        match args[i].as_str() {
            "--look" => {
                look = Some(PathBuf::from(&args[i + 1]));
                i += 1;
            }
            "--set" => {
                let (k, v) = args[i + 1].split_once('=').ok_or("--set Key=Value")?;
                sets.push((k.to_string(), v.to_string()));
                i += 1;
            }
            "--mood" => {
                mood = args[i + 1].parse().map_err(|_| "--mood 0..3")?;
                i += 1;
            }
            "--tmvs-linear" => tmvs_linear = true,
            "--dump" => {
                dumps.push((args[i + 1].clone(), PathBuf::from(&args[i + 2])));
                i += 2;
            }
            "--lut" => {
                lut_override = Some(PathBuf::from(&args[i + 1]));
                i += 1;
            }
            "--frame-mode" => {
                frame_mode = args[i + 1].parse().map_err(|_| "--frame-mode 0..4")?;
                i += 1;
            }
            "--photo" => photo = 1.0,
            "--focus" => {
                focus_m = args[i + 1].parse().map_err(|_| "--focus m")?;
                i += 1;
            }
            "--input-scale" => {
                input_scale = args[i + 1].parse().map_err(|_| "--input-scale k")?;
                i += 1;
            }
            other => return Err(format!("unknown option {other}")),
        }
        i += 1;
    }
    let values = param_values(&pack, look.as_deref(), &sets)?;
    let fj: Value = serde_json::from_str(&std::fs::read_to_string(input.join("frame.json")).map_err(|e| format!("frame.json: {e}"))?)
        .map_err(|e| format!("frame.json: {e}"))?;
    let img = image::open(input.join("color.png")).map_err(|e| format!("color.png: {e}"))?.to_rgba8();
    let (w, h) = img.dimensions();
    let depth_raw = std::fs::read(input.join("depth.r32")).map_err(|e| format!("depth.r32: {e}"))?;
    if depth_raw.len() != (w * h * 4) as usize {
        return Err("depth.r32 does not match color.png".into());
    }
    let f = |k: &str, i: usize| fj[k][i].as_f64().unwrap_or(0.0) as f32;
    // The capture holds the light as the game set it; the host's frame.sun_color is linearised.
    let sun = |i: usize| {
        let c = f("sun_color", i);
        if c <= 0.04045 { c / 12.92 } else { ((c + 0.055) / 1.055).powf(2.4) }
    };
    let near = fj["near"].as_f64().unwrap_or(0.1) as f32;
    let frame_bytes = |slot: f32| -> Vec<u8> {
        let night = if mood > 2.5 { 1.0 } else { 0.0 };
        let sunset = if (mood - 2.0).abs() < 0.5 || mood < 0.5 { 1.0 } else { 0.0 };
        let v: [f32; 44] = [
            w as f32, h as f32, 1.0 / w as f32, 1.0 / h as f32, // size
            fj["time"].as_f64().unwrap_or(0.0) as f32, 1.0 / 60.0, 0.0, 0.0, // time
            near, 0.0, near, 0.0, // depth_lin: linear = z / (d + w)
            f("tan_half_fov", 0), f("tan_half_fov", 1), w as f32 / h as f32, 0.0, // view
            f("sun_uv", 0), f("sun_uv", 1), 1.0, fj["sun_above"].as_f64().unwrap_or(1.0) as f32, // sun
            sun(0), sun(1), sun(2), 0.0, // sun_color
            f("sun_view", 0), f("sun_view", 1), f("sun_view", 2), 0.0, // sun_view
            0.6, 0.65, 0.7, 0.0, // fog
            mood, night, sunset, 0.0, // mood
            1.0, 0.8, slot, 1.0, // exposure (w: a pack owns the tone curve)
            frame_mode, 1.0, 1.0, photo, // mode: x as --frame-mode, y MSAA samples of the main pass (1 = off), z samples per video frame
        ];
        v.iter().flat_map(|x| x.to_le_bytes()).collect()
    };

    let g = gpu()?;
    let frame_hdr = uniform(&g, &frame_bytes(1.0));
    let frame_ldr = uniform(&g, &frame_bytes(0.0));
    let params = uniform(&g, &params_bytes(&pack, &values)?);
    let sampler = g.device.create_sampler(&wgpu::SamplerDescriptor {
        address_mode_u: wgpu::AddressMode::ClampToEdge,
        address_mode_v: wgpu::AddressMode::ClampToEdge,
        address_mode_w: wgpu::AddressMode::ClampToEdge,
        mag_filter: wgpu::FilterMode::Linear,
        min_filter: wgpu::FilterMode::Linear,
        ..Default::default()
    });
    let g0_layout = g.device.create_bind_group_layout(&wgpu::BindGroupLayoutDescriptor {
        label: Some("group0"),
        entries: &[
            wgpu::BindGroupLayoutEntry {
                binding: 0,
                visibility: wgpu::ShaderStages::FRAGMENT,
                ty: wgpu::BindingType::Buffer { ty: wgpu::BufferBindingType::Uniform, has_dynamic_offset: false, min_binding_size: None },
                count: None,
            },
            wgpu::BindGroupLayoutEntry {
                binding: 1,
                visibility: wgpu::ShaderStages::FRAGMENT,
                ty: wgpu::BindingType::Buffer { ty: wgpu::BufferBindingType::Uniform, has_dynamic_offset: false, min_binding_size: None },
                count: None,
            },
            wgpu::BindGroupLayoutEntry {
                binding: 2,
                visibility: wgpu::ShaderStages::FRAGMENT,
                ty: wgpu::BindingType::Sampler(wgpu::SamplerBindingType::Filtering),
                count: None,
            },
        ],
    });
    let group0 = |frame: &wgpu::Buffer| {
        g.device.create_bind_group(&wgpu::BindGroupDescriptor {
            label: Some("group0"),
            layout: &g0_layout,
            entries: &[
                wgpu::BindGroupEntry { binding: 0, resource: frame.as_entire_binding() },
                wgpu::BindGroupEntry { binding: 1, resource: params.as_entire_binding() },
                wgpu::BindGroupEntry { binding: 2, resource: wgpu::BindingResource::Sampler(&sampler) },
            ],
        })
    };
    let g0_hdr = group0(&frame_hdr);
    let g0_ldr = group0(&frame_ldr);

    // Inputs: the game's image (8 bit), the depth.
    let color8 = make_tex(&g, "color8", w, h, wgpu::TextureFormat::Rgba8Unorm);
    g.queue.write_texture(
        wgpu::TexelCopyTextureInfo { texture: &color8.tex, mip_level: 0, origin: wgpu::Origin3d::ZERO, aspect: wgpu::TextureAspect::All },
        img.as_raw(),
        wgpu::TexelCopyBufferLayout { offset: 0, bytes_per_row: Some(w * 4), rows_per_image: Some(h) },
        wgpu::Extent3d { width: w, height: h, depth_or_array_layers: 1 },
    );
    let depth = make_tex(&g, "depth", w, h, wgpu::TextureFormat::R32Float);
    let lamps = make_tex(&g, "lamps", (w / 8).max(1), (h / 8).max(1), wgpu::TextureFormat::Rgba16Float);
    g.queue.write_texture(
        wgpu::TexelCopyTextureInfo { texture: &depth.tex, mip_level: 0, origin: wgpu::Origin3d::ZERO, aspect: wgpu::TextureAspect::All },
        &depth_raw,
        wgpu::TexelCopyBufferLayout { offset: 0, bytes_per_row: Some(w * 4), rows_per_image: Some(h) },
        wgpu::Extent3d { width: w, height: h, depth_or_array_layers: 1 },
    );

    // The host's focus distance (PLUGIN-API 8.3), metres.
    let focus = make_tex(&g, "focus", 1, 1, wgpu::TextureFormat::R32Float);
    g.queue.write_texture(
        wgpu::TexelCopyTextureInfo { texture: &focus.tex, mip_level: 0, origin: wgpu::Origin3d::ZERO, aspect: wgpu::TextureAspect::All },
        &focus_m.to_le_bytes(),
        wgpu::TexelCopyBufferLayout { offset: 0, bytes_per_row: Some(4), rows_per_image: Some(1) },
        wgpu::Extent3d { width: 1, height: 1, depth_or_array_layers: 1 },
    );

    // Pass machinery.
    let tex_entry = |binding: u32, dim: wgpu::TextureViewDimension, filt: bool| wgpu::BindGroupLayoutEntry {
        binding,
        visibility: wgpu::ShaderStages::FRAGMENT,
        ty: wgpu::BindingType::Texture { sample_type: wgpu::TextureSampleType::Float { filterable: filt }, view_dimension: dim, multisampled: false },
        count: None,
    };
    let draw = |src: &str, entry: &str, views: &[(&wgpu::TextureView, wgpu::TextureViewDimension, bool)], target: &Tex, g0: &wgpu::BindGroup| -> Result<(), String> {
        let entries: Vec<_> = views.iter().enumerate().map(|(k, v)| tex_entry(k as u32, v.1, v.2)).collect();
        let g1_layout = g.device.create_bind_group_layout(&wgpu::BindGroupLayoutDescriptor { label: Some("group1"), entries: &entries });
        let pl = g.device.create_pipeline_layout(&wgpu::PipelineLayoutDescriptor {
            label: None,
            bind_group_layouts: &[Some(&g0_layout), Some(&g1_layout)],
            immediate_size: 0,
        });
        let scope = g.device.push_error_scope(wgpu::ErrorFilter::Validation);
        let module = g.device.create_shader_module(wgpu::ShaderModuleDescriptor { label: Some(entry), source: wgpu::ShaderSource::Wgsl(src.into()) });
        let pipe = g.device.create_render_pipeline(&wgpu::RenderPipelineDescriptor {
            label: Some(entry),
            layout: Some(&pl),
            vertex: wgpu::VertexState { module: &module, entry_point: Some("tmvs_check_vs"), compilation_options: Default::default(), buffers: &[] },
            fragment: Some(wgpu::FragmentState {
                module: &module,
                entry_point: Some(entry),
                compilation_options: Default::default(),
                targets: &[Some(wgpu::ColorTargetState { format: target.format, blend: None, write_mask: wgpu::ColorWrites::ALL })],
            }),
            primitive: wgpu::PrimitiveState::default(),
            depth_stencil: None,
            multisample: wgpu::MultisampleState::default(),
            multiview_mask: None,
            cache: None,
        });
        let bind_entries: Vec<_> =
            views.iter().enumerate().map(|(k, v)| wgpu::BindGroupEntry { binding: k as u32, resource: wgpu::BindingResource::TextureView(v.0) }).collect();
        let g1 = g.device.create_bind_group(&wgpu::BindGroupDescriptor { label: Some("group1"), layout: &g1_layout, entries: &bind_entries });
        let mut enc = g.device.create_command_encoder(&Default::default());
        {
            let mut pass = enc.begin_render_pass(&wgpu::RenderPassDescriptor {
                label: Some(entry),
                color_attachments: &[Some(wgpu::RenderPassColorAttachment {
                    view: &target.view,
                    depth_slice: None,
                    resolve_target: None,
                    ops: wgpu::Operations { load: wgpu::LoadOp::Clear(wgpu::Color::BLACK), store: wgpu::StoreOp::Store },
                })],
                depth_stencil_attachment: None,
                timestamp_writes: None,
                occlusion_query_set: None,
                multiview_mask: None,
            });
            pass.set_pipeline(&pipe);
            pass.set_bind_group(0, g0, &[]);
            pass.set_bind_group(1, &g1, &[]);
            pass.draw(0..3, 0..1);
        }
        g.queue.submit(Some(enc.finish()));
        if let Some(e) = pollster::block_on(scope.pop()) {
            return Err(format!("{entry}: {e}"));
        }
        Ok(())
    };
    let tool_src = format!(
        "{}\n{}\nconst TOOL_INPUT_SCALE: f32 = {:?};\n{}",
        PRELUDE.replace("//PARAMS//", &params_layout(&pack)?.0),
        VERTEX,
        input_scale,
        TOOL_PASSES
    );
    let d2 = wgpu::TextureViewDimension::D2;

    // Step 1: the scene in linear light.
    let mut scene = make_tex(&g, "scene", w, h, wgpu::TextureFormat::Rgba16Float);
    draw(&tool_src, if tmvs_linear { "tool_linear_tmvs" } else { "tool_linear" }, &[(&color8.view, d2, true)], &scene, &g0_hdr)?;

    // Targets.
    let mut targets: HashMap<String, Tex> = HashMap::new();
    for t in pack.manifest["shader"]["targets"].as_array().cloned().unwrap_or_default() {
        let name = t["name"].as_str().ok_or("target without name")?.to_string();
        let scale = t["scale"].as_f64().unwrap_or(1.0);
        let format = target_format(t["format"].as_str().unwrap_or("rgba16float"))?;
        // A persistent target is 1x1 and starts as zero (this runner renders one frame).
        let persistent = t["persistent"].as_bool().unwrap_or(false);
        let tw = if persistent { 1 } else { ((w as f64 * scale).ceil() as u32).max(1) };
        let th = if persistent { 1 } else { ((h as f64 * scale).ceil() as u32).max(1) };
        targets.insert(name.clone(), make_tex(&g, &name, tw, th, format));
    }
    let mut luts: HashMap<String, (wgpu::Texture, wgpu::TextureView)> = HashMap::new();
    for l in pack.manifest["shader"]["luts"].as_array().cloned().unwrap_or_default() {
        let name = l["name"].as_str().ok_or("lut without name")?.to_string();
        let file = lut_override.clone().unwrap_or_else(|| pack.dir.join(l["file"].as_str().unwrap_or("")));
        luts.insert(name, load_cube(&g, &file)?);
    }

    // Pack textures (`texture:<name>`, PNG): Rgba8UnormSrgb unless "srgb": false, as the host makes them.
    let mut pack_textures: HashMap<String, Tex> = HashMap::new();
    for t in pack.manifest["shader"]["textures"].as_array().cloned().unwrap_or_default() {
        let name = t["name"].as_str().ok_or("texture without name")?.to_string();
        let file = pack.dir.join(t["file"].as_str().unwrap_or(""));
        let img = image::open(&file).map_err(|e| format!("texture {name}: {e}"))?.to_rgba8();
        let (tw, th) = img.dimensions();
        let format = if t["srgb"].as_bool().unwrap_or(true) { wgpu::TextureFormat::Rgba8UnormSrgb } else { wgpu::TextureFormat::Rgba8Unorm };
        let tex = make_tex(&g, &name, tw, th, format);
        g.queue.write_texture(
            wgpu::TexelCopyTextureInfo { texture: &tex.tex, mip_level: 0, origin: wgpu::Origin3d::ZERO, aspect: wgpu::TextureAspect::All },
            &img,
            wgpu::TexelCopyBufferLayout { offset: 0, bytes_per_row: Some(tw * 4), rows_per_image: Some(th) },
            wgpu::Extent3d { width: tw, height: th, depth_or_array_layers: 1 },
        );
        pack_textures.insert(name, tex);
    }
    let aliases = host_step_aliases(&pack);

    let default_slot = pack.manifest["shader"]["slot"].as_str().unwrap_or("after-scene").to_string();
    let all = passes(&pack);
    let slot_of = |p: &Value| p["slot"].as_str().map(str::to_string).unwrap_or_else(|| default_slot.clone());
    for slot in ["hdr", "after-scene"] {
        for p in all.iter().filter(|p| slot_of(p) == slot) {
            let name = p["name"].as_str().unwrap_or("?");
            let file = p["shader"].as_str().ok_or("pass without shader")?;
            let entry = p["entry"].as_str().unwrap_or("fs_main");
            let src = module_source(&pack, file)?;
            let skipped = |p: &Value| photo == 0.0 && p["skip_if"].as_array().is_some_and(|l| l.iter().any(|t| t == "frame.mode.w==0"));
            if skipped(p) {
                continue;
            }
            let mut views: Vec<(&wgpu::TextureView, wgpu::TextureViewDimension, bool)> = Vec::new();
            for inp in p["inputs"].as_array().cloned().unwrap_or_default() {
                let inp = inp.as_str().unwrap_or("");
                if inp == "scene" {
                    views.push((&scene.view, d2, true));
                } else if all.iter().any(|q| skipped(q) && q["output"] == inp) && !all.iter().any(|q| !skipped(q) && q["output"] == inp) {
                    views.push((&scene.view, d2, true));
                } else if inp == "depth" {
                    views.push((&depth.view, d2, false));
                } else if inp == "focus" {
                    views.push((&focus.view, d2, false));
                } else if inp == "lamps" {
                    // The host's lamp pyramid (1/8 size, rgba16float, linear): black here, as when the chain does not run.
                    views.push((&lamps.view, d2, true));
                } else if let Some(l) = inp.strip_prefix("lut:") {
                    // lut:@Param is the LUT the param picks (an index into the pack's LUTs, -1 = the neutral one).
                    let wanted: String = if let Some(param) = l.strip_prefix('@') {
                        let idx: i64 = values.get(&param.to_lowercase()).and_then(|v| v.parse::<f64>().ok()).unwrap_or(-1.0) as i64;
                        let list = pack.manifest["shader"]["luts"].as_array().cloned().unwrap_or_default();
                        let pick = if idx >= 0 { list.get(idx as usize) } else { list.iter().find(|x| x["name"] == "neutral").or(list.first()) };
                        pick.and_then(|x| x["name"].as_str()).ok_or(format!("{name}: no lut for {l}"))?.to_string()
                    } else {
                        l.to_string()
                    };
                    let lut = luts.get(&wanted).ok_or(format!("{name}: no lut {wanted}"))?;
                    views.push((&lut.1, wgpu::TextureViewDimension::D3, true));
                } else if let Some(tn) = inp.strip_prefix("texture:") {
                    let t = pack_textures.get(tn).ok_or(format!("{name}: no texture {tn}"))?;
                    views.push((&t.view, d2, true));
                } else {
                    let inp = aliases.get(inp).map(String::as_str).unwrap_or(inp);
                    let t = targets.get(inp).ok_or(format!("{name}: no input {inp}"))?;
                    views.push((&t.view, d2, filterable(t.format)));
                }
            }
            let output = p["output"].as_str().unwrap_or("scene");
            let g0 = if slot == "hdr" { &g0_hdr } else { &g0_ldr };
            if output == "scene" {
                let next = make_tex(&g, "scene", w, h, wgpu::TextureFormat::Rgba16Float);
                draw(&src, entry, &views, &next, g0).map_err(|e| format!("pass {name}: {e}"))?;
                drop(views);
                scene = next;
            } else {
                let t = targets.get(output).ok_or(format!("{name}: no output {output}"))?;
                draw(&src, entry, &views, t, g0).map_err(|e| format!("pass {name}: {e}"))?;
            }
        }
    }

    for (name, file) in &dumps {
        // A host step's output (taa_out) is its input here, as for the passes that read it.
        let name = aliases.get(name.as_str()).unwrap_or(name);
        let t = if name == "scene" { &scene } else { targets.get(name).ok_or(format!("--dump: no target {name}"))? };
        let o = make_tex(&g, "dump", t.w, t.h, wgpu::TextureFormat::Rgba8Unorm);
        draw(&tool_src, "tool_dump", &[(&t.view, d2, filterable(t.format))], &o, &g0_ldr)?;
        image::save_buffer(file, &read_back(&g, &o), o.w, o.h, image::ColorType::Rgba8).map_err(|e| e.to_string())?;
    }
    let o = make_tex(&g, "out", w, h, wgpu::TextureFormat::Rgba8Unorm);
    draw(&tool_src, "tool_encode", &[(&scene.view, d2, true)], &o, &g0_ldr)?;
    let px = read_back(&g, &o);
    let rgb: Vec<u8> = px.chunks(4).flat_map(|c| [c[0], c[1], c[2]]).collect();
    image::save_buffer(&out, &rgb, w, h, image::ColorType::Rgb8).map_err(|e| e.to_string())?;
    println!("{} written ({}x{})", out.display(), w, h);
    Ok(())
}

// ---------------------------------------------------------------------------------------------------------------
// compare
// ---------------------------------------------------------------------------------------------------------------

fn compare(args: &[String]) -> Result<(), String> {
    let a = image::open(&args[0]).map_err(|e| format!("{}: {e}", args[0]))?.to_rgb8();
    let b = image::open(&args[1]).map_err(|e| format!("{}: {e}", args[1]))?.to_rgb8();
    if a.dimensions() != b.dimensions() {
        return Err(format!("sizes differ: {:?} {:?}", a.dimensions(), b.dimensions()));
    }
    let (w, h) = a.dimensions();
    let mut crop = (0, 0, w, h);
    let mut diff_out: Option<String> = None;
    let mut i = 2;
    while i < args.len() {
        match args[i].as_str() {
            "--diff" => {
                diff_out = Some(args[i + 1].clone());
                i += 1;
            }
            "--crop" => {
                let v: Vec<u32> = args[i + 1].split(',').filter_map(|x| x.parse().ok()).collect();
                if v.len() == 4 {
                    crop = (v[0], v[1], v[2], v[3]);
                }
                i += 1;
            }
            other => return Err(format!("unknown option {other}")),
        }
        i += 1;
    }
    let mut hist = [0u64; 256];
    let (mut sum, mut sq, mut n) = (0f64, 0f64, 0u64);
    let mut signed = [0f64; 3];
    let mut diff = image::RgbImage::new(crop.2, crop.3);
    for y in crop.1..crop.1 + crop.3 {
        for x in crop.0..crop.0 + crop.2 {
            let pa = a.get_pixel(x, y);
            let pb = b.get_pixel(x, y);
            let mut m = 0u8;
            for c in 0..3 {
                let d = pa[c] as i32 - pb[c] as i32;
                signed[c] += d as f64;
                let ad = d.unsigned_abs() as u8;
                hist[ad as usize] += 1;
                sum += ad as f64;
                sq += (d * d) as f64;
                n += 1;
                m = m.max(ad);
            }
            let v = (m as u32 * 8).min(255) as u8;
            diff.put_pixel(x - crop.0, y - crop.1, image::Rgb([v, v, v]));
        }
    }
    let mae = sum / n as f64;
    let rmse = (sq / n as f64).sqrt();
    let psnr = if rmse > 0.0 { 20.0 * (255.0 / rmse).log10() } else { f64::INFINITY };
    let mut acc = 0u64;
    let mut p99 = 0;
    for (k, c) in hist.iter().enumerate() {
        acc += c;
        if acc as f64 >= 0.99 * n as f64 {
            p99 = k;
            break;
        }
    }
    let over = |t: usize| hist[t + 1..].iter().sum::<u64>() as f64 / n as f64 * 100.0;
    let px = (n / 3) as f64;
    println!(
        "mae {:.2}  rmse {:.2}  psnr {:.1} dB  p99 {}  >4 {:.2} %  >16 {:.2} %  bias r {:+.2} g {:+.2} b {:+.2}",
        mae,
        rmse,
        psnr,
        p99,
        over(4),
        over(16),
        signed[0] / px,
        signed[1] / px,
        signed[2] / px
    );
    if let Some(p) = diff_out {
        diff.save(&p).map_err(|e| e.to_string())?;
    }
    Ok(())
}
