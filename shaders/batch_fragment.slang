#include "batch_texture.slangh"

[shader("fragment")]
float4 ps_main(float2 uv : TEXCOORD0, float4 color : TEXCOORD1,
               float4 mask : TEXCOORD2) : SV_Target
{
    float4 pixel = SAMPLE(uv);
    return (mask.x * pixel + mask.y * pixel.a + mask.z) * color;
}
