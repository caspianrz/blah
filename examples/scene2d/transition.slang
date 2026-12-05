#ifdef BLAH_DIRECT3D
Texture2D u_outgoing : register(t0);
Texture2D u_incoming : register(t1);
SamplerState u_outgoing_sampler : register(s0);
SamplerState u_incoming_sampler : register(s1);
#define SAMPLE_OUT(uv) u_outgoing.Sample(u_outgoing_sampler, uv)
#define SAMPLE_IN(uv) u_incoming.Sample(u_incoming_sampler, uv)
#else
[[vk::binding(0, 2)]]
Sampler2D u_outgoing : register(t0);
[[vk::binding(1, 2)]]
Sampler2D u_incoming : register(t1);
#define SAMPLE_OUT(uv) u_outgoing.Sample(uv)
#define SAMPLE_IN(uv) u_incoming.Sample(uv)
#endif

[[vk::binding(0, 3)]]
cbuffer TransitionSettings : register(b0)
{
    float u_progress;
    float u_elapsed;
    float2 u_resolution;
};

[shader("fragment")]
float4 ps_main(float2 uv : TEXCOORD0) : SV_Target
{
    const float x = uv.x * u_resolution.x;
    const float edge = u_progress * u_resolution.x + sin(uv.y * 35 + u_elapsed * 8) * 4;
    return lerp(SAMPLE_IN(uv), SAMPLE_OUT(uv), smoothstep(edge - 1, edge + 1, x));
}
