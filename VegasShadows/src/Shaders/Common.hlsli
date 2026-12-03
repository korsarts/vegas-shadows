// Partes comuns aos shaders de tela do Vegas Shadows (ps_3_0 / vs_3_0).

struct VertexData {
    float4 position : POSITION;
    float2 uv : TEXCOORD0;
};

struct VertexOutput {
    float4 positionSS : POSITION;
    float2 uv : TEXCOORD0;
};

struct PixelInput {
    float2 uv : TEXCOORD0;
};

struct PixelOutput {
    float4 color : COLOR0;
};

#ifdef VS

// Constantes preenchidas pela engine para todo ImageSpaceShader (mesmo padrão do VPAO).
float4 GeometryOffset : register(c0);
float4 TextureOffset : register(c1);

VertexOutput Main(VertexData vertex) {
    VertexOutput output;
    output.positionSS.xy = vertex.position.xy - (float2(2, -2) * GeometryOffset.xy);
    output.positionSS.zw = vertex.position.zw;
    output.uv = vertex.uv + TextureOffset.xy;
    return output;
}

#else

// DepthParams = (near, far, far - near, near * far).
// INTZ com depth invertido (1 = perto, 0 = longe), como no DOF do Depth Resolve.
static const float SkyDepth = 1e-7f;

float LinearizeDepth(float depth, float4 depthParams) {
    return depthParams.w / (depth * depthParams.z + depthParams.x);
}

#endif
