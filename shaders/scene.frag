#version 330 core
in vec3 vWorld;
in vec3 vNormal;
in vec2 vUV;
in float vKind;

out vec4 FragColor;

uniform vec3 viewPos;
uniform vec2 res;
uniform float time;
uniform vec3 entityPos;
uniform float entityFade;
uniform int numLights;
uniform vec3 lightPos[16];
uniform float lightInt[16];

// ---- 哈希 / 值噪声 (运行时程序化纹理, 无外部图片) ----
float hash(vec2 p)
{
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}
float vnoise(vec2 p)
{
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash(i), b = hash(i + vec2(1, 0));
    float c = hash(i + vec2(0, 1)), d = hash(i + vec2(1, 1));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}
float fbm(vec2 p)
{
    float v = 0.0, a = 0.5;
    for (int i = 0; i < 3; ++i) { v += a * vnoise(p); p *= 2.13; a *= 0.5; }
    return v;
}

void main()
{
    vec3 N = normalize(vNormal);
    vec3 albedo;
    vec3 emissive = vec3(0.0);
    float alpha = 1.0;
    float entMask = 0.0;

    if (vKind < 0.5 || (vKind > 4.5 && vKind < 5.5)) {
        // ---- 墙纸: 单调黄 + 竖条纹 + 污渍 + 踢脚线 ----
        vec3 base = vec3(0.72, 0.63, 0.36);
        float stripe = 0.94 + 0.06 * sin(vUV.x * 42.0);
        float stain = fbm(vUV * vec2(2.6, 1.7) + 7.3);
        base *= stripe * (0.80 + 0.35 * stain);
        float trim = 1.0 - smoothstep(0.10, 0.14, fract(vUV.y));
        base = mix(base, base * 0.55, trim * 0.8);
        // 水渍霉斑(低恐: 陈旧感)
        float mold = smoothstep(0.62, 0.80, fbm(vUV * vec2(1.3, 2.2) + 31.7));
        base = mix(base, vec3(0.35, 0.33, 0.22), mold * 0.45);
        if (vKind > 4.5) {
            // ---- 人形阴影渍: 墙上立着的模糊暗痕, 像有人站过 ----
            float su = fract(vUV.x);
            float vv = vUV.y;
            float cx = 0.5 + 0.05 * sin(vv * 5.0);
            float w = 0.16 * (0.6 + 0.4 * fbm(vec2(vv * 3.0, 2.0)));
            w *= mix(1.0, 0.45, smoothstep(0.86, 0.93, vv)); // 顶部收窄成头部
            float m = smoothstep(w, w * 0.55, abs(su - cx))
                    * smoothstep(1.08, 0.98, vv) * smoothstep(-0.05, 0.10, vv);
            m *= 0.75 + 0.25 * fbm(vUV * 7.0 + 3.3);
            base = mix(base, vec3(0.09, 0.085, 0.065), clamp(m, 0.0, 1.0) * 0.85);
        }
        albedo = base;
    } else if (vKind < 1.5) {
        // ---- 地毯: 潮湿米黄 + 细网格 + 大片污渍 ----
        vec3 base = vec3(0.55, 0.47, 0.28);
        float grid = 0.92 + 0.08 * sin(vUV.x * 90.0) * sin(vUV.y * 90.0);
        float dirt = fbm(vUV * 3.1 + 3.7);
        base *= grid * (0.70 + 0.45 * dirt);
        float patch = smoothstep(0.60, 0.85, fbm(vUV * 1.1 + 17.9));
        base = mix(base, vec3(0.30, 0.26, 0.17), patch * 0.6);
        albedo = base;
    } else if (vKind < 2.5) {
        // ---- 天花板: 方块吊顶 + 缝隙 + 水渍 ----
        vec3 base = vec3(0.78, 0.74, 0.60);
        vec2 g = fract(vUV * 1.0);
        float seam = step(g.x, 0.03) + step(g.y, 0.03);
        base *= 1.0 - 0.35 * min(seam, 1.0);
        base *= 0.85 + 0.3 * fbm(vUV * 2.3 + 11.1);
        float ring = smoothstep(0.55, 0.75, fbm(vUV * 1.7 + 5.5));
        base = mix(base, vec3(0.55, 0.48, 0.33), ring * 0.5);
        albedo = base;
    } else if (vKind < 3.5) {
        // ---- 荧光灯面板: 自发光 + 静态电流纹, 亮度跟随该灯光强 ----
        float hum = 0.94 + 0.06 * sin(vWorld.x * 37.0 + vWorld.z * 11.0);
        int li = clamp(int(floor(vUV.x)), 0, 15);
        emissive = vec3(1.0, 0.96, 0.80) * 1.55 * hum * max(lightInt[li], 0.04);
        albedo = vec3(1.0);
    } else if (vKind < 5.5) {
        // ---- 黑洞门洞: 吸光的黑暗开口, 只有极暗门框 ----
        vec2 d = fract(vUV);
        float frame = smoothstep(0.0, 0.06, d.x) * smoothstep(1.0, 0.94, d.x)
                    * smoothstep(0.0, 0.04, d.y);
        albedo = mix(vec3(0.05, 0.045, 0.035), vec3(0.008, 0.007, 0.006), frame);
    } else {
        // ---- 人影实体: 头肩收窄的纯黑轮廓, 边缘微糊 ----
        float eu = vUV.x, ev = vUV.y;
        float cx = 0.5 + 0.008 * sin(ev * 9.0);
        float w = 0.49 * mix(1.0, 0.55, smoothstep(0.80, 0.88, ev));
        float m = smoothstep(w, w * 0.92, abs(eu - cx))
                * smoothstep(1.0, 0.97, ev) * smoothstep(0.0, 0.03, ev);
        // 透明剪影: 轮廓外全透明无底板, 走近时随 entityFade 淡去
        entMask = clamp(m, 0.0, 1.0);
        albedo = vec3(0.02, 0.019, 0.016);
        alpha = entMask * entityFade;
    }

    // ---- 光照: 环境光 + 最多16个点光源(平方衰减) ----
    vec3 ambient = vec3(0.24, 0.215, 0.15) * albedo;
    vec3 lit = vec3(0.0);
    for (int k = 0; k < 16; ++k) {
        if (k >= numLights) break;
        vec3 L = lightPos[k] - vWorld;
        float d = length(L);
        L /= max(d, 1e-4);
        float atten = 1.0 / (1.0 + 0.12 * d + 0.06 * d * d);
        float diff = max(dot(N, L), 0.0);
        lit += vec3(1.0, 0.93, 0.72) * diff * atten * lightInt[k] * 2.4 * albedo;
    }
    vec3 color = ambient + lit + emissive;

    // ---- 指数雾: 远处吞没在昏黄里 ----
    float dist = length(viewPos - vWorld);
    float fog = clamp(1.0 - exp(-pow(dist * 0.06, 2.0)), 0.0, 1.0);
    vec3 fogColor = vec3(0.075, 0.068, 0.045);
    color = mix(color, fogColor, fog);

    // ---- 低恐: 缓慢呼吸暗角 + 极轻胶片颗粒(非强闪) ----
    vec2 q = gl_FragCoord.xy / res;
    float vig = smoothstep(1.05, 0.35, length(q - 0.5) * 1.55);
    color *= mix(0.72, 1.0, vig) * (0.97 + 0.03 * sin(time * 0.7));
    color += (hash(gl_FragCoord.xy) - 0.5) * 0.015;

    FragColor = vec4(color, alpha);
}
