// Reference renderer for level lighting: a path tracer on Metal ray tracing,
// for Macs, where Unreal's own Path Tracer does not run.
//
//   swiftc -O pathtrace.swift -o pathtrace
//   ./pathtrace --test
//   ./pathtrace <scene.json> <triangles> <colours.json> <out prefix> [samples] [width] [height] [bounce]
//
// Lengths come in centimetres and are traced in metres. Lamps are in candela,
// so the output is luminance in cd/m2: <out>_<camera>.bin holds, for each
// pixel, RGB of the direct light and then RGB of all light, as 32-bit floats.
// Surfaces are diffuse with one colour per texture. Lamps have no reach limit.
//
// With "bounce", lamps end at their reach, as in the game, and the file holds
// for each pixel the place (m), the lux of bounced light there, and the normal.
import Foundation
import Metal

struct Lamp {
    var at = SIMD4<Float>()      // w: candela
    var color = SIMD4<Float>()   // w: source radius
    var aim = SIMD4<Float>()     // w: cosine of the inner cone
    var along = SIMD4<Float>()   // w: source length
    var cone = SIMD4<Float>(-2, 0, 0, 0) // x: cosine of the outer cone, y: reach or 0
}
struct View {
    var at = SIMD4<Float>(), x = SIMD4<Float>(), y = SIMD4<Float>(), z = SIMD4<Float>()
    var size = SIMD4<UInt32>()   // width, height, lamps, bounces
    var run = SIMD4<UInt32>()    // sample, mode (1: probes, 2: bounced light, 3: normals), 0, 0
}

let shader = """
#include <metal_stdlib>
#include <metal_raytracing>
using namespace metal; using namespace raytracing;
struct Lamp { float4 at, color, aim, along, cone; };
struct View { float4 at, x, y, z; uint4 size, run; };
struct Random { uint s; float next() { s = s * 747796405u + 2891336453u; uint w = ((s >> ((s >> 28) + 4)) ^ s) * 277803737u; return min(float((w >> 22) ^ w) * 2.3283064e-10f, 0.99999994f); } };
uint mix(uint a, uint b) { a ^= b + 0x9e3779b9u + (a << 6) + (a >> 2); a *= 0x85ebca6bu; return a ^ (a >> 13); }

// Light a lamp sends from p towards x, before shadows and the surface.
float power(constant Lamp& l, float3 p, float3 x) {
    float3 d = x - p; float r2 = max(dot(d, d), 1e-4f); float3 w = d / sqrt(r2);
    float s = 1;
    if (l.cone.x > -1.5f) { float t = saturate((dot(w, l.aim.xyz) - l.cone.x) / max(l.aim.w - l.cone.x, 1e-4f)); s = t * t; }
    if (l.cone.y > 0) { float q = r2 / (l.cone.y * l.cone.y); float k = saturate(1 - q * q); s *= k * k; }
    return l.at.w * s / r2;
}

// Light arriving directly, from one lamp chosen in proportion to what each could give.
float3 direct(float3 x, float3 n, constant Lamp* lamps, uint count, primitive_acceleration_structure scene, thread Random& rnd) {
    float sum = 0; uint pick = 0; float chosen = 0;
    for (uint i = 0; i < count; ++i) {
        float3 d = lamps[i].at.xyz - x;
        // The part along a tube can face the surface where its middle does not.
        float facing = max(dot(n, normalize(d)), lamps[i].along.w > 0 ? 0.05f : 0.0f);
        float w = facing > 0 ? power(lamps[i], lamps[i].at.xyz, x) * facing * max3(lamps[i].color.x, lamps[i].color.y, lamps[i].color.z) : 0;
        if (w <= 0) continue;
        sum += w;
        if (rnd.next() * sum < w) { pick = i; chosen = w; }
    }
    if (sum <= 0) return 0;
    constant Lamp& l = lamps[pick];
    float z = rnd.next() * 2 - 1, a = rnd.next() * 6.2831853f;
    float3 ball = float3(sqrt(max(0.0f, 1 - z * z)) * float2(cos(a), sin(a)), z);
    float3 p = l.at.xyz + ball * l.color.w + l.along.xyz * l.along.w * (rnd.next() - 0.5f);
    float3 d = p - x; float r = length(d); d /= max(r, 1e-4f);
    float c = dot(n, d);
    if (c <= 0) return 0;
    // A lamp sits inside its fixture, so the last bit of the way is not tested.
    ray shadow; shadow.origin = x; shadow.direction = d; shadow.min_distance = 1e-4f; shadow.max_distance = r - min(0.4f, r * 0.5f);
    intersector<triangle_data> tracer; tracer.accept_any_intersection(true); tracer.assume_geometry_type(geometry_type::triangle);
    if (tracer.intersect(shadow, scene).type != intersection_type::none) return 0;
    return l.color.xyz * power(l, p, x) * c * sum / chosen;
}

kernel void trace(uint2 id [[thread_position_in_grid]], constant View& v [[buffer(0)]], constant Lamp* lamps [[buffer(1)]],
    const device packed_float3* corners [[buffer(2)]], const device packed_float3* colors [[buffer(3)]],
    device packed_float3* out [[buffer(4)]], primitive_acceleration_structure scene [[buffer(5)]]) {
    uint pixel = id.y * v.size.x + id.x;
    Random rnd; rnd.s = mix(mix(pixel, v.run.x), 77u); rnd.next();
    float2 at = (float2(id) + float2(rnd.next(), rnd.next())) / float2(v.size.xy) * 2 - 1;
    if (v.run.y >= 2) at = (float2(id) + 0.5f) / float2(v.size.xy) * 2 - 1;
    float3 o = v.at.xyz, d;
    float3 first = 0, all = 0, carry = 1;
    float3 n;
    if (v.run.y == 1) { o = v.at.xyz + v.x.xyz * at.x + v.y.xyz * at.y; n = v.z.xyz; all = first = direct(o, n, lamps, v.size.z, scene, rnd); }
    else {
        d = normalize(v.x.xyz + v.y.xyz * at.x - v.z.xyz * at.y * float(v.size.y) / float(v.size.x));
        intersector<triangle_data> tracer; tracer.assume_geometry_type(geometry_type::triangle);
        for (uint bounce = 0; bounce < v.size.w; ++bounce) {
            ray r; r.origin = o; r.direction = d; r.min_distance = 1e-4f; r.max_distance = 10000;
            auto hit = tracer.intersect(r, scene);
            if (hit.type == intersection_type::none) break;
            uint t = hit.primitive_id;
            float3 a = corners[t * 3], b = corners[t * 3 + 1], c = corners[t * 3 + 2];
            n = normalize(cross(b - a, c - a)); if (dot(n, d) > 0) n = -n;
            o = o + d * hit.distance + n * 1e-3f;
            if (bounce == 0 && v.run.y == 3) { first = n; break; }
            if (bounce == 0 && v.run.y == 2) first = o;
            else carry *= float3(colors[t]);
            float3 light = carry * direct(o, n, lamps, v.size.z, scene, rnd) / M_PI_F;
            if (v.run.y == 2) { if (bounce > 0) all += light * M_PI_F; }
            else { if (bounce == 0) first = light; all += light; }
            float z = rnd.next(), g = rnd.next() * 6.2831853f, s = sqrt(z);
            float3 u = normalize(abs(n.x) > 0.5f ? cross(n, float3(0, 1, 0)) : cross(n, float3(1, 0, 0))), w = cross(n, u);
            d = normalize(u * s * cos(g) + w * s * sin(g) + n * sqrt(max(0.0f, 1 - z)));
        }
    }
    out[pixel * 2] = float3(out[pixel * 2]) + first; out[pixel * 2 + 1] = float3(out[pixel * 2 + 1]) + all;
}
"""

func stop(_ text: String) -> Never { FileHandle.standardError.write((text + "\n").data(using: .utf8)!); exit(1) }
func open() -> MTLDevice {
    if let found = MTLCreateSystemDefaultDevice(), found.supportsRaytracing { return found }
    stop("This Mac has no Metal ray tracing.")
}
func compile() -> MTLComputePipelineState {
    do { return try device.makeComputePipelineState(function: device.makeLibrary(source: shader, options: nil).makeFunction(name: "trace")!) }
    catch { stop("Shader: \(error)") }
}
let device = open()
let queue = device.makeCommandQueue()!
let pipeline = compile()

final class Scene {
    let corners: MTLBuffer, colors: MTLBuffer, lamps: MTLBuffer, lampCount: Int, tree: MTLAccelerationStructure
    init(corners c: [Float], colors k: [Float], lamps l: [Lamp]) {
        corners = device.makeBuffer(bytes: c, length: c.count * 4)!
        colors = device.makeBuffer(bytes: k, length: k.count * 4)!
        lamps = device.makeBuffer(bytes: l, length: max(l.count, 1) * MemoryLayout<Lamp>.stride)!
        lampCount = l.count
        let shape = MTLAccelerationStructureTriangleGeometryDescriptor()
        shape.vertexBuffer = corners; shape.vertexStride = 12; shape.vertexFormat = .float3
        shape.triangleCount = c.count / 9; shape.opaque = true
        let plan = MTLPrimitiveAccelerationStructureDescriptor(); plan.geometryDescriptors = [shape]
        let size = device.accelerationStructureSizes(descriptor: plan)
        tree = device.makeAccelerationStructure(size: size.accelerationStructureSize)!
        let work = queue.makeCommandBuffer()!, build = work.makeAccelerationStructureCommandEncoder()!
        build.build(accelerationStructure: tree, descriptor: plan,
            scratchBuffer: device.makeBuffer(length: max(size.buildScratchBufferSize, 16), options: .storageModePrivate)!, scratchBufferOffset: 0)
        build.endEncoding(); work.commit(); work.waitUntilCompleted()
        if let error = work.error { stop("Build: \(error)") }
    }
    func render(_ view: View, samples: Int) -> [Float] {
        let width = Int(view.size.x), height = Int(view.size.y), count = width * height * 6
        let out = device.makeBuffer(length: count * 4, options: .storageModeShared)!
        memset(out.contents(), 0, count * 4)
        for sample in 0..<samples {
            var v = view; v.size.z = UInt32(lampCount); v.run.x = UInt32(sample)
            // One command buffer a sample keeps the screen responsive.
            let work = queue.makeCommandBuffer()!, step = work.makeComputeCommandEncoder()!
            step.setComputePipelineState(pipeline)
            step.setBytes(&v, length: MemoryLayout<View>.stride, index: 0)
            step.setBuffer(lamps, offset: 0, index: 1); step.setBuffer(corners, offset: 0, index: 2)
            step.setBuffer(colors, offset: 0, index: 3); step.setBuffer(out, offset: 0, index: 4)
            step.setAccelerationStructure(tree, bufferIndex: 5)
            step.dispatchThreads(MTLSize(width: width, height: height, depth: 1), threadsPerThreadgroup: MTLSize(width: 8, height: 8, depth: 1))
            step.endEncoding(); work.commit(); work.waitUntilCompleted()
            if let error = work.error { stop("Trace: \(error)") }
        }
        let raw = out.contents().bindMemory(to: Float.self, capacity: count)
        return (0..<count).map { raw[$0] / Float(samples) }
    }
}

func box(_ s: Float) -> [Float] {
    var out: [Float] = []
    for axis in 0..<3 { for side in [-s, s] {
        func p(_ a: Float, _ b: Float) -> [Float] { var v: [Float] = [0, 0, 0]; v[axis] = side; v[(axis + 1) % 3] = a; v[(axis + 2) % 3] = b; return v }
        out += p(-s, -s) + p(s, -s) + p(s, s) + p(-s, -s) + p(s, s) + p(-s, s)
    } }
    return out
}

func test() {
    var failed = false
    func check(_ name: String, _ got: Float, _ want: Float, _ tolerance: Float) {
        let ok = abs(got / want - 1) <= tolerance; if !ok { failed = true }
        print("\(ok ? "ok  " : "FAIL") \(name): \(got), exact \(want)")
    }
    var lamp = Lamp(); lamp.at = SIMD4(0, 0, 0, 100); lamp.color = SIMD4(1, 1, 1, 0)
    let shape = box(2), triangles = shape.count / 9
    // A 100 cd lamp 1.5 m above a tiny level probe: 100 / 1.5^2 lux.
    var probe = View(); probe.at = SIMD4(0, 0, -1.5, 0); probe.x = SIMD4(0.001, 0, 0, 0); probe.y = SIMD4(0, 0.001, 0, 0); probe.z = SIMD4(0, 0, 1, 0)
    probe.size = SIMD4(8, 8, 0, 1); probe.run.y = 1
    let black = Scene(corners: shape, colors: [Float](repeating: 0, count: triangles * 3), lamps: [lamp])
    check("inverse square, lux", black.render(probe, samples: 4)[0], 100 / 2.25, 0.001)
    // The same light from four lamps of a quarter each, chosen at random.
    var quarter = lamp; quarter.at.w = 25
    let four = Scene(corners: shape, colors: [Float](repeating: 0, count: triangles * 3), lamps: [quarter, quarter, quarter, quarter])
    check("choice among lamps, lux", four.render(probe, samples: 4)[0], 100 / 2.25, 0.001)
    // In a closed room all light is absorbed: mean illuminance = flux / (area * (1 - albedo)).
    // Seen from the centre, a wall point's luminance is albedo * illuminance / pi.
    for albedo in [Float(0.3), 0.7] {
        let room = Scene(corners: shape, colors: [Float](repeating: albedo, count: triangles * 3), lamps: [lamp])
        var sum: Float = 0, weight: Float = 0
        let n = 96
        for (x, y, z) in [(SIMD4<Float>(1, 0, 0, 0), SIMD4<Float>(0, 1, 0, 0), SIMD4<Float>(0, 0, 1, 0)),
                          (SIMD4<Float>(0, 0, 1, 0), SIMD4<Float>(1, 0, 0, 0), SIMD4<Float>(0, 1, 0, 0))] {
            var eye = View(); eye.x = x; eye.y = y; eye.z = z; eye.size = SIMD4(UInt32(n), UInt32(n), 0, 40)
            // 90 degrees across a face of the cube: every pixel covers the same wall area.
            for (i, value) in room.render(eye, samples: 256).enumerated() where i % 6 == 3 { sum += value; weight += 1 }
        }
        check("energy balance at albedo \(albedo), cd/m2", sum / weight, albedo / .pi * 400 * .pi / (96 * (1 - albedo)), 0.01)
    }
    exit(failed ? 1 : 0)
}

let arguments = CommandLine.arguments
if arguments.count > 1 && arguments[1] == "--test" { test() }
guard arguments.count >= 5 else { stop("pathtrace <scene.json> <triangles> <colours.json> <out prefix> [samples] [width] [height]") }
func json(_ path: String) -> [String: Any] {
    guard let data = FileManager.default.contents(atPath: path), let root = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else { stop("Cannot read \(path)") }
    return root
}
func floats(_ value: Any?) -> [Float] { (value as? [NSNumber] ?? []).map { $0.floatValue } }
func number(_ value: Any?) -> Float { (value as? NSNumber)?.floatValue ?? 0 }
let root = json(arguments[1]), palette = json(arguments[3])
guard let raw = FileManager.default.contents(atPath: arguments[2]) else { stop("Cannot read \(arguments[2])") }
let corners = raw.withUnsafeBytes { Array($0.bindMemory(to: Float.self)) }.map { $0 / 100 }
var colors: [Float] = []
for surface in root["surfaces"] as? [[String: Any]] ?? [] {
    var c = floats(palette[surface["texture"] as? String ?? ""]); if c.count != 3 { c = [0.2, 0.2, 0.2] }
    for _ in 0..<Int(number(surface["triangles"])) { colors += c }
}
guard corners.count == colors.count * 3, !corners.isEmpty else { stop("Triangles and surfaces do not match") }
let lamps: [Lamp] = (root["lamps"] as? [[String: Any]] ?? []).map { l in
    let at = floats(l["at"]), aim = floats(l["aim"]), along = floats(l["along"]), color = floats(l["color"])
    var out = Lamp()
    out.at = SIMD4(at[0] / 100, at[1] / 100, at[2] / 100, number(l["candela"]))
    out.color = SIMD4(color[0], color[1], color[2], number(l["radius"]) / 100)
    out.aim = SIMD4(aim[0], aim[1], aim[2], cos(number(l["inner"]) * .pi / 180))
    out.along = SIMD4(along[0], along[1], along[2], number(l["length"]) / 100)
    if arguments.count > 8 { out.cone.y = number(l["reach"]) / 100 }
    if l["outer"] != nil { out.cone.x = cos(number(l["outer"]) * .pi / 180) }
    return out
}
let samples = arguments.count > 5 ? Int(arguments[5]) ?? 64 : 64
let width = arguments.count > 6 ? UInt32(arguments[6]) ?? 480 : 480, height = arguments.count > 7 ? UInt32(arguments[7]) ?? 270 : 270
let scene = Scene(corners: corners, colors: colors, lamps: lamps)
for (index, value) in (root["cameras"] as? [Any] ?? []).enumerated() {
    let c = floats(value)
    var view = View()
    view.at = SIMD4(c[0] / 100, c[1] / 100, c[2] / 100, 0)
    view.x = SIMD4(c[3], c[4], c[5], 0); view.y = SIMD4(c[6], c[7], c[8], 0); view.z = SIMD4(c[9], c[10], c[11], 0)
    view.size = SIMD4(width, height, 0, 8)
    let started = Date()
    var picture: [Float]
    if arguments.count > 8 {
        view.run.y = 3
        let normals = scene.render(view, samples: 1)
        view.run.y = 2
        let light = scene.render(view, samples: samples)
        picture = stride(from: 0, to: light.count, by: 6).flatMap { light[$0..<$0 + 6] + normals[$0..<$0 + 3] }
    } else { picture = scene.render(view, samples: samples) }
    let file = "\(arguments[4])_\(index).bin"
    guard FileManager.default.createFile(atPath: file, contents: picture.withUnsafeBytes { Data($0) }) else { stop("Cannot write \(file)") }
    print("\(file) \(corners.count / 9) triangles, \(lamps.count) lamps, \(String(format: "%.1f", Date().timeIntervalSince(started))) s")
}
