static const uint MaxPointLights = 8;
static const float AmbientStrength = 0.12;
static const float SpecularStrength = 0.25;
static const float SpecularExponent = 32.0;

struct FragmentInput
{
	[[vk::location(0)]] float3 color;
	[[vk::location(1)]] float3 worldPosition;
	[[vk::location(2)]] float3 worldNormal;
};

struct LightingData
{
	float4 cameraPosition;
	float4 directionalDirectionIntensity;
	float4 directionalColor;
	float4 pointPositions[MaxPointLights];
	float4 pointColors[MaxPointLights];
	uint4 counts;
};

[[vk::binding(0, 0)]] ConstantBuffer<LightingData> lighting;

float3 applyLight(float3 albedo, float3 normal, float3 viewDirection, float3 lightDirection, float3 lightColor, float intensity)
{
	const float diffuse = max(dot(normal, lightDirection), 0.0);
	const float3 halfDirection = normalize(lightDirection + viewDirection);
	const float specular = diffuse > 0.0 ? pow(max(dot(normal, halfDirection), 0.0), SpecularExponent) : 0.0;
	return (albedo * diffuse + SpecularStrength * specular) * lightColor * intensity;
}

float4 fragmentMain(FragmentInput input) : SV_Target0
{
	const float3 normal = normalize(input.worldNormal);
	const float3 viewDirection = normalize(lighting.cameraPosition.xyz - input.worldPosition);
	float3 result = input.color * AmbientStrength;

	if (lighting.counts.x > 0)
	{
		const float3 directionToLight = normalize(-lighting.directionalDirectionIntensity.xyz);
		result += applyLight(input.color, normal, viewDirection, directionToLight,
			lighting.directionalColor.xyz, lighting.directionalDirectionIntensity.w);
	}

	for (uint index = 0; index < lighting.counts.y; ++index)
	{
		const float3 toLight = lighting.pointPositions[index].xyz - input.worldPosition;
		const float distanceToLight = length(toLight);
		const float range = lighting.pointPositions[index].w;
		if (distanceToLight < range)
		{
			const float attenuation = 1.0 - distanceToLight / range;
			result += applyLight(input.color, normal, viewDirection, toLight / max(distanceToLight, 0.0001),
				lighting.pointColors[index].xyz, lighting.pointColors[index].w * attenuation);
		}
	}

	return float4(result, 1.0);
}
