enum CoordinateSpace {
	WORLD,
	UV,
}

struct DrawItem {
	float2 pos;
	float2 size;
	float2 uv;
	float2 uv1;
	float4 color;
	int texture_index;
	int sampler_index;
	CoordinateSpace space;
};

struct Camera {
	float4x4 view;
	float4x4 proj;
};

struct UniformData {
	float4x4 view_from_world;
	float4x4 clip_from_view;
	DrawItem* draw_items;
	float time;
};

float4x4 translatePosition(float2 pos) {
	return float4x4(
		float4(1.f, 0.f, 0.f, pos.x),
		float4(0.f, 1.f, 0.f, pos.y),
		float4(0.f, 0.f, 1.f, 0.f),
		float4(0.f, 0.f, 0.f, 1.f)
	);
}

float4x4 scaleMatrix(float2 scale) {
	return float4x4(
		float4(scale.x, 0.f, 0.f, 0.f),
		float4(0.f, scale.y, 0.f, 0.f),
		float4(0.f, 0.f, 1.f, 0.f),
		float4(0.f, 0.f, 0.f, 1.f)
	);
}

struct Vertex_Out {
	float4 pos : SV_Position;
	float4 color;
	float2 uv;
	int texture_index;
	int sampler_index;
};

// Push constants
struct ShaderInput {
	uint64_t* reserved;
	UniformData* uniform;
}

static const float2 bot_left = float2(-.5f, -.5f);
static const float2 bot_right = float2(.5f, -.5f);
static const float2 top_right = float2(.5f, .5f);
static const float2 top_left = float2(-.5f, .5f);

static const float2 Quad[4] = float2[4](
		bot_left, bot_right, top_right, top_left
    );



[[shader("vertex")]]
Vertex_Out vertMain(uint vertexID : SV_VulkanVertexID, uint instanceId: SV_VulkanInstanceID, uniform ShaderInput constants) {
	Vertex_Out ret;

	DrawItem item = constants.uniform.draw_items[instanceId];
	float4x4 proj = constants.uniform.clip_from_view;
	float4x4 view = constants.uniform.view_from_world;
	float4 baseCoord = float4(Quad[vertexID], float2(1.f));

	if(item.space == CoordinateSpace::WORLD) {
		float4x4 model = mul(translatePosition(item.pos), scaleMatrix(item.size));
		float4x4 viewproj = mul(proj, view);
		float4x4 mvp = mul(viewproj, model);
		ret.pos = mul(mvp, baseCoord);
	} else {
		float2 offset = item.size / 2.f;
		float2 fact = baseCoord.xy * 2.f; // baseCoord in range [-1, 1]
		offset *= fact;
		ret.pos = float4(item.pos + offset, float2(1.f));
		ret.pos = ret.pos * 2.f - 1.f;
	}

	// uv trick works for coords in range [0, 1]
	float2 base = baseCoord.xy + .5f;
	ret.uv = ((1.f - base) * item.uv) + (item.uv1 * base);

	ret.texture_index = item.texture_index;
	ret.sampler_index = item.sampler_index;
	ret.color = item.color;
	return ret;
}

struct Fragment_Out {
	float4 color : SV_Target0;
};

[[vk::binding(0, 0)]]
Texture2D[] textures;

[[vk::binding(1, 0)]]
RWTexture2D<float4>[] images;

[[vk::binding(2, 0)]]
SamplerState[] samplers;

[[shader("pixel")]]
Fragment_Out fragMain(Vertex_Out input, uniform ShaderInput constants) {
	Fragment_Out ret;
	SamplerState sampler = samplers[input.sampler_index];

	if(input.texture_index != -1) {
		Texture2D tex = textures[input.texture_index];
		ret.color = tex.Sample(sampler, input.uv).rgba;
	} else {
		ret.color = input.color;
	}

	return ret;
}
