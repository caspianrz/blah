struct BatchVertex
{
    float2 position : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float4 color : TEXCOORD2;
    float4 mask : TEXCOORD3;
};

struct BatchVaryings
{
    float2 uv : TEXCOORD0;
    float4 color : TEXCOORD1;
    float4 mask : TEXCOORD2;
    // Keep the Direct3D pixel inputs in the first three signature registers.
    float4 position : SV_Position;
};

[[vk::binding(0, 1)]]
cbuffer BatchTransform : register(b0)
{
    row_major float4x4 u_matrix;
};

[shader("vertex")]
BatchVaryings vs_main(BatchVertex input)
{
    BatchVaryings output;
    output.position = mul(float4(input.position, 0, 1), u_matrix);
#ifdef BLAH_SDL_GPU
    output.position.z = clamp(output.position.z, 0.0, output.position.w);
#endif
    output.uv = input.uv;
    output.color = input.color;
    output.mask = input.mask;
    return output;
}
