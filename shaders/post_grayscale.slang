#include "batch_texture.slangh"

[[vk::binding(0, 3)]]
cbuffer GrayscaleSettings : register(b0)
{
    float u_amount;
};

[shader("fragment")]
float4 ps_main(float2 uv : TEXCOORD0) : SV_Target
{
    float4 color = SAMPLE(uv);
    float luminance = dot(color.rgb, float3(0.2126, 0.7152, 0.0722));
    return float4(lerp(color.rgb, luminance.xxx, saturate(u_amount)), color.a);
}
