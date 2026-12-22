// Downscales one captured monitor and converts it to planar YUV 4:2:0 (BT.601,
// limited range) in a single pass, so only 1.5 bytes per pixel leave the GPU.
//
// Target layout, one 8-bit channel, `size` wide and 1.5 * `size` high:
//   +-------------------+
//   |         Y         |
//   +---------+---------+
//   |    U    |    V    |
//   +---------+---------+
//
// Compiled at build time: VSMain -> vs_4_0, PSMain -> ps_4_0.
cbuffer Constants : register(b0) {
    float2 origin;  // source coordinate of the picture's top-left corner
    float2 axisX;   // source step along the picture's width (handles rotation)
    float2 axisY;   // source step along the picture's height
    float2 size;    // picture size in pixels
    int taps;       // samples per axis inside one luma pixel
    int3 unused;
};
Texture2D<float4> source : register(t0);
SamplerState linearClamp : register(s0);

float4 VSMain(uint id : SV_VertexID) : SV_Position {
    const float2 t = float2((id << 1) & 2, id & 2);
    return float4(t.x * 2 - 1, 1 - t.y * 2, 0, 1);
}

float4 PSMain(float4 position : SV_Position) : SV_Target {
    // Position and extent, in picture pixels, of the area this sample covers.
    float2 center = position.xy;
    float extent = 1;
    float4 weights = float4(0.257, 0.504, 0.098, 16.0 / 255);
    if (position.y > size.y) {
        const bool v = position.x > size.x / 2;
        center = (position.xy - float2(v ? size.x / 2 : 0, size.y)) * 2;
        extent = 2;
        weights = v ? float4(0.439, -0.368, -0.071, 128.0 / 255) : float4(-0.148, -0.291, 0.439, 128.0 / 255);
    }
    const int count = taps * (int)extent;
    float3 sum = 0;
    [loop] for (int j = 0; j < count; ++j) {
        [loop] for (int i = 0; i < count; ++i) {
            const float2 t = (center + ((float2(i, j) + 0.5) / count - 0.5) * extent) / size;
            sum += source.SampleLevel(linearClamp, origin + t.x * axisX + t.y * axisY, 0).rgb;
        }
    }
    return dot(sum / (count * count), weights.rgb) + weights.a;
}
