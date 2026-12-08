#version 450

layout(set = 0, binding = 0) uniform SceneUBO {
    mat4 view;
    mat4 proj;
    mat4 dirLightVP;
    mat4 spotLightVP;
    vec4 viewPos;
    vec4 dirLightDir;
    vec4 dirLightColor;
    vec4 spotLightPos;
    vec4 spotLightDir;
    vec4 spotLightParams;
} scene;

layout(set = 0, binding = 1) uniform sampler2DShadow dirShadowMap;
layout(set = 0, binding = 2) uniform sampler2DShadow spotShadowMap;

layout(set = 1, binding = 1) uniform sampler2D albedoMap;
layout(set = 1, binding = 2) uniform sampler2D specularMap;
layout(set = 1, binding = 3) uniform sampler2D emissiveMap;

layout(push_constant) uniform PushConsts {
    float time;
    int nonTrivial;
} pc;

layout(location = 0) in vec3 fragPos;
layout(location = 1) in vec3 fragNormal;
layout(location = 2) in vec2 fragUV;
layout(location = 3) in vec4 fragPosDirLight;
layout(location = 4) in vec4 fragPosSpotLight;

layout(location = 0) out vec4 outColor;

float calcShadow(sampler2DShadow shadowSampler, vec4 posLight) {
    vec3 proj = posLight.xyz / posLight.w;
    proj.xy = proj.xy * 0.5 + 0.5;
    if (proj.z > 1.0 || proj.z < 0.0 || proj.x < 0.0 || proj.x > 1.0 || proj.y < 0.0 || proj.y > 1.0)
        return 1.0;
    return texture(shadowSampler, proj);
}

void main() {
    vec2 uv = fragUV;
    vec4 albedoColor;
    if (pc.nonTrivial == 1) {
        vec2 uv1 = uv + vec2(sin(pc.time + uv.y * 6.28) * 0.04, cos(pc.time + uv.x * 6.28) * 0.04);
        albedoColor = mix(texture(albedoMap, uv1), texture(albedoMap, uv * 2.0 + pc.time * 0.1), 0.5);
    } else {
        albedoColor = texture(albedoMap, uv);
    }

    vec3 N = normalize(fragNormal);
    vec3 V = normalize(scene.viewPos.xyz - fragPos);
    float specFactor = texture(specularMap, uv).r;

    vec3 ambient = 0.15 * albedoColor.rgb;

    // Направленный свет + тень
    vec3 L_dir = normalize(-scene.dirLightDir.xyz);
    float diffDir = max(dot(N, L_dir), 0.0);
    vec3 H_dir = normalize(L_dir + V);
    float specDir = pow(max(dot(N, H_dir), 0.0), 32.0) * specFactor;
    float shadowDir = calcShadow(dirShadowMap, fragPosDirLight);
    vec3 dirContrib = shadowDir * scene.dirLightDir.w * scene.dirLightColor.rgb * (diffDir * albedoColor.rgb + specDir);

    // Прожектор + тень (Задание на 5)
    vec3 L_spotVec = scene.spotLightPos.xyz - fragPos;
    float dSpot = length(L_spotVec);
    vec3 L_spot = normalize(L_spotVec);
    float atten = 1.0 / (1.0 + 0.05 * dSpot + 0.02 * dSpot * dSpot);
    float theta = dot(L_spot, normalize(-scene.spotLightDir.xyz));
    float spotCone = clamp((theta - scene.spotLightParams.y) / max(scene.spotLightParams.x - scene.spotLightParams.y, 0.0001), 0.0, 1.0);
    float diffSpot = max(dot(N, L_spot), 0.0);
    vec3 H_spot = normalize(L_spot + V);
    float specSpot = pow(max(dot(N, H_spot), 0.0), 32.0) * specFactor;
    float shadowSpot = calcShadow(spotShadowMap, fragPosSpotLight);
    vec3 spotContrib = shadowSpot * scene.spotLightParams.z * atten * spotCone * vec3(1.0, 0.9, 0.7) * (diffSpot * albedoColor.rgb + specSpot);

    vec3 emissive = texture(emissiveMap, uv).rgb;
    outColor = vec4(ambient + dirContrib + spotContrib + emissive, 1.0);
}