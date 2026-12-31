// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Runs a series of compute shaders over and over, and times each of them on the GPU. lab.py writes the commands for it,
// which it reads from stdin:
//   buffer <name> <bytes> [file]
//   pipeline <name> <file.spv> <subgroup size, or 0> [specialization constants]
//   pass <pipeline> <groups x> <y> <z> [push constants: @buffer, u<integer>, f<number>] [bindings: =buffer]
//   run <milliseconds> <counters: 0 or 1> <time every pass: 0 or 1>
//   dump <buffer> <bytes> <file>
//   beside ... the same as pass, but the next pass doesn't wait for it

#include <vulkan/vulkan.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <vector>

struct LabBuffer
{
	VkBuffer handle;
	VkDeviceSize bytes;
	VkDeviceAddress address;
	char* mapped;
};

struct LabPipeline
{
	VkPipeline handle;
	std::string statistics;
};

struct LabPass
{
	std::string pipeline;
	uint32_t groups[3];
	std::vector<char> constants;
	std::vector<VkDescriptorBufferInfo> bindings;
	bool hasBarrier;
};

constexpr uint32_t kConstantsBytes = 128;
constexpr uint32_t kBindings = 6;
constexpr uint32_t kMaxPasses = 1024;

static void Check(VkResult result, const char* what)
{
	if (result == VK_SUCCESS)
		return;
	std::fprintf(stderr, "%s failed: %d\n", what, result);
	std::exit(1);
}

static std::vector<char> ReadFile(const std::string& path)
{
	std::ifstream file(path, std::ios::binary);
	if (!file)
	{
		std::fprintf(stderr, "can't read %s\n", path.c_str());
		std::exit(1);
	}
	return {std::istreambuf_iterator<char>(file), {}};
}

class Lab final
{
public:
	Lab();
	void AddBuffer(std::istream& line);
	void AddPipeline(std::istream& line);
	void AddPass(std::istream& line, bool hasBarrier);
	void Run(std::istream& line);
	void Dump(std::istream& line);

private:
	void Record(VkQueryPool counters, bool timesEach);
	void Submit(const void* next);
	void ReadCounters();
	template <typename Function> Function Get(const char* name) const
	{
		return reinterpret_cast<Function>(vkGetInstanceProcAddr(_instance, name));
	}

	VkInstance _instance;
	VkPhysicalDevice _physical = VK_NULL_HANDLE;
	VkPhysicalDeviceProperties _properties;
	bool _hasCounters = false;
	bool _hasStatistics = false;
	VkDevice _device;
	VkQueue _queue;
	VkDescriptorSetLayout _setLayout;
	VkPipelineLayout _layout;
	VkQueryPool _times;
	VkCommandBuffer _commands;
	PFN_vkCmdPushDescriptorSetKHR _pushDescriptors;
	std::map<std::string, LabBuffer> _buffers;
	std::map<std::string, LabPipeline> _pipelines;
	std::vector<LabPass> _passes;
};

Lab::Lab()
{
	VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};
	application.apiVersion = VK_API_VERSION_1_3;
	VkInstanceCreateInfo instance{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
	instance.pApplicationInfo = &application;
	Check(vkCreateInstance(&instance, nullptr, &_instance), "vkCreateInstance");
	uint32_t count = 8;
	VkPhysicalDevice devices[8];
	vkEnumeratePhysicalDevices(_instance, &count, devices);
	for (uint32_t index = 0; index < count; ++index)
	{
		VkPhysicalDeviceProperties properties;
		vkGetPhysicalDeviceProperties(devices[index], &properties);
		const bool isCpu = properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;
		if (isCpu != (std::getenv("LAB_CPU") != nullptr) || _physical != VK_NULL_HANDLE)
			continue;
		_physical = devices[index];
		_properties = properties;
	}
	std::printf("device %s\n", _properties.deviceName);

	vkEnumerateDeviceExtensionProperties(_physical, nullptr, &count, nullptr);
	std::vector<VkExtensionProperties> available(count);
	vkEnumerateDeviceExtensionProperties(_physical, nullptr, &count, available.data());
	const auto has = [&](const char* name)
	{
		return std::ranges::any_of(available, [&](const auto& item) { return !std::strcmp(item.extensionName, name); });
	};
	_hasCounters = has(VK_KHR_PERFORMANCE_QUERY_EXTENSION_NAME);
	_hasStatistics = has(VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME);

	std::vector<const char*> extensions{VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME};
	void* next = nullptr;
	VkPhysicalDevicePerformanceQueryFeaturesKHR counters{
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PERFORMANCE_QUERY_FEATURES_KHR, next, VK_TRUE};
	if (_hasCounters)
	{
		extensions.push_back(VK_KHR_PERFORMANCE_QUERY_EXTENSION_NAME);
		next = &counters;
	}
	VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR statistics{
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_EXECUTABLE_PROPERTIES_FEATURES_KHR, next, VK_TRUE};
	if (_hasStatistics)
	{
		extensions.push_back(VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME);
		next = &statistics;
	}
	VkPhysicalDeviceVulkan13Features features13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, next};
	features13.subgroupSizeControl = features13.computeFullSubgroups = features13.maintenance4 = VK_TRUE;
	VkPhysicalDeviceVulkan12Features features12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &features13};
	features12.bufferDeviceAddress = features12.hostQueryReset = features12.scalarBlockLayout = VK_TRUE;
	features12.shaderFloat16 = VK_TRUE;
	VkPhysicalDeviceVulkan11Features features11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, &features12};
	features11.storageBuffer16BitAccess = VK_TRUE;
	VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &features11};
	features.features.shaderInt16 = VK_TRUE;
	const float priority = 1;
	const VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, 0, 1, &priority};
	VkDeviceCreateInfo device{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &features};
	device.queueCreateInfoCount = 1;
	device.pQueueCreateInfos = &queue;
	device.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
	device.ppEnabledExtensionNames = extensions.data();
	Check(vkCreateDevice(_physical, &device, nullptr, &_device), "vkCreateDevice");
	vkGetDeviceQueue(_device, 0, 0, &_queue);
	_pushDescriptors = Get<PFN_vkCmdPushDescriptorSetKHR>("vkCmdPushDescriptorSetKHR");

	std::vector<VkDescriptorSetLayoutBinding> bindings;
	for (uint32_t index = 0; index < kBindings; ++index)
		bindings.push_back({index, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
	const VkDescriptorSetLayoutCreateInfo setLayout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr,
		VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR, kBindings, bindings.data()};
	Check(vkCreateDescriptorSetLayout(_device, &setLayout, nullptr, &_setLayout), "vkCreateDescriptorSetLayout");
	const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, kConstantsBytes};
	const VkPipelineLayoutCreateInfo layout{
		VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &_setLayout, 1, &range};
	Check(vkCreatePipelineLayout(_device, &layout, nullptr, &_layout), "vkCreatePipelineLayout");

	const VkQueryPoolCreateInfo times{
		VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, nullptr, 0, VK_QUERY_TYPE_TIMESTAMP, kMaxPasses + 1, 0};
	Check(vkCreateQueryPool(_device, &times, nullptr, &_times), "vkCreateQueryPool");
	const VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr,
		VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, 0};
	VkCommandPool pool;
	Check(vkCreateCommandPool(_device, &poolInfo, nullptr, &pool), "vkCreateCommandPool");
	const VkCommandBufferAllocateInfo allocate{
		VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
	Check(vkAllocateCommandBuffers(_device, &allocate, &_commands), "vkAllocateCommandBuffers");
}

void Lab::AddBuffer(std::istream& line)
{
	std::string name, path;
	LabBuffer buffer{};
	line >> name >> buffer.bytes >> path;
	VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
	info.size = buffer.bytes;
	info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
	Check(vkCreateBuffer(_device, &info, nullptr, &buffer.handle), "vkCreateBuffer");
	VkMemoryRequirements requirements;
	vkGetBufferMemoryRequirements(_device, buffer.handle, &requirements);
	VkPhysicalDeviceMemoryProperties memory;
	vkGetPhysicalDeviceMemoryProperties(_physical, &memory);
	constexpr VkMemoryPropertyFlags kFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
		VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
	uint32_t type = 0;
	while ((requirements.memoryTypeBits >> type & 1) == 0 ||
		(memory.memoryTypes[type].propertyFlags & kFlags) != kFlags)
	{
		if (++type == memory.memoryTypeCount)
			Check(VK_ERROR_OUT_OF_DEVICE_MEMORY, "finding memory that the CPU can write");
	}
	const VkMemoryAllocateFlagsInfo flags{
		VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, nullptr, VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT, 0};
	const VkMemoryAllocateInfo allocate{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &flags, requirements.size, type};
	VkDeviceMemory handle;
	Check(vkAllocateMemory(_device, &allocate, nullptr, &handle), "vkAllocateMemory");
	Check(vkBindBufferMemory(_device, buffer.handle, handle, 0), "vkBindBufferMemory");
	Check(vkMapMemory(_device, handle, 0, VK_WHOLE_SIZE, 0, reinterpret_cast<void**>(&buffer.mapped)), "vkMapMemory");
	const VkBufferDeviceAddressInfo address{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, nullptr, buffer.handle};
	buffer.address = vkGetBufferDeviceAddress(_device, &address);
	std::memset(buffer.mapped, 0, buffer.bytes);
	if (!path.empty())
	{
		const std::vector<char> content = ReadFile(path);
		std::memcpy(buffer.mapped, content.data(), std::min<size_t>(content.size(), buffer.bytes));
	}
	_buffers[name] = buffer;
}

void Lab::AddPipeline(std::istream& line)
{
	std::string name, path;
	uint32_t subgroupSize;
	line >> name >> path >> subgroupSize;
	std::vector<uint32_t> values{std::istream_iterator<uint32_t>(line), {}};
	std::vector<VkSpecializationMapEntry> entries;
	for (uint32_t id = 0; id < values.size(); ++id)
		entries.push_back({id, id * 4, 4});
	const VkSpecializationInfo specialization{
		static_cast<uint32_t>(entries.size()), entries.data(), values.size() * 4, values.data()};
	const std::vector<char> code = ReadFile(path);
	const VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, code.size(),
		reinterpret_cast<const uint32_t*>(code.data())};
	VkShaderModule module;
	Check(vkCreateShaderModule(_device, &moduleInfo, nullptr, &module), "vkCreateShaderModule");
	const VkPipelineShaderStageRequiredSubgroupSizeCreateInfo size{
		VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO, nullptr, subgroupSize};
	VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
	info.flags = _hasStatistics ? VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR : 0;
	info.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, subgroupSize ? &size : nullptr, 0,
		VK_SHADER_STAGE_COMPUTE_BIT, module, "main", &specialization};
	info.layout = _layout;
	LabPipeline pipeline;
	Check(vkCreateComputePipelines(_device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline.handle), name.c_str());
	if (_hasStatistics)
	{
		const VkPipelineExecutableInfoKHR executable{
			VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_INFO_KHR, nullptr, pipeline.handle, 0};
		const auto get = Get<PFN_vkGetPipelineExecutableStatisticsKHR>("vkGetPipelineExecutableStatisticsKHR");
		uint32_t count = 0;
		get(_device, &executable, &count, nullptr);
		std::vector<VkPipelineExecutableStatisticKHR> all(count, {VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_STATISTIC_KHR});
		get(_device, &executable, &count, all.data());
		for (const auto& item : all)
		{
			const std::string_view label = item.name;
			for (const char* wanted : {"Instruction Count", "SEND Count", "Loop Count", "Spill Count",
				"Max dispatch width", "Max live registers"})
			{
				if (label == wanted)
					pipeline.statistics += std::string(label) + "=" + std::to_string(item.value.u64) + "; ";
			}
		}
	}
	std::printf("pipeline %s: %s\n", name.c_str(), pipeline.statistics.c_str());
	_pipelines[name] = pipeline;
}

void Lab::AddPass(std::istream& line, bool hasBarrier)
{
	LabPass pass;
	pass.hasBarrier = hasBarrier;
	line >> pass.pipeline >> pass.groups[0] >> pass.groups[1] >> pass.groups[2];
	const auto add = [&](auto value)
	{
		const char* const bytes = reinterpret_cast<const char*>(&value);
		pass.constants.insert(pass.constants.end(), bytes, bytes + sizeof value);
	};
	for (std::string word; line >> word;)
	{
		const std::string rest = word.substr(1);
		switch (word[0])
		{
		case '@': add(_buffers.at(rest).address); break;
		case 'u': add(static_cast<uint32_t>(std::stoul(rest))); break;
		case 'f': add(std::stof(rest)); break;
		case '=': pass.bindings.push_back({_buffers.at(rest).handle, 0, VK_WHOLE_SIZE}); break;
		default: Check(VK_ERROR_UNKNOWN, word.c_str());
		}
	}
	pass.constants.resize(kConstantsBytes);
	_passes.push_back(std::move(pass));
}

void Lab::Record(VkQueryPool counters, bool timesEach)
{
	const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
	Check(vkBeginCommandBuffer(_commands, &begin), "vkBeginCommandBuffer");
	vkCmdResetQueryPool(_commands, _times, 0, kMaxPasses + 1);
	vkCmdWriteTimestamp(_commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, _times, 0);
	for (uint32_t index = 0; index < _passes.size(); ++index)
	{
		const LabPass& pass = _passes[index];
		if (counters != VK_NULL_HANDLE)
			vkCmdBeginQuery(_commands, counters, index, 0);
		vkCmdBindPipeline(_commands, VK_PIPELINE_BIND_POINT_COMPUTE, _pipelines.at(pass.pipeline).handle);
		vkCmdPushConstants(_commands, _layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, kConstantsBytes, pass.constants.data());
		std::vector<VkWriteDescriptorSet> writes;
		for (uint32_t binding = 0; binding < pass.bindings.size(); ++binding)
			writes.push_back({VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, binding, 0, 1,
				VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &pass.bindings[binding], nullptr});
		if (!writes.empty())
			_pushDescriptors(_commands, VK_PIPELINE_BIND_POINT_COMPUTE, _layout, 0,
				static_cast<uint32_t>(writes.size()), writes.data());
		vkCmdDispatch(_commands, pass.groups[0], pass.groups[1], pass.groups[2]);
		const VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT,
			VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
		if (pass.hasBarrier)
			vkCmdPipelineBarrier(_commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
				0, 1, &barrier, 0, nullptr, 0, nullptr);
		if (counters != VK_NULL_HANDLE)
			vkCmdEndQuery(_commands, counters, index);
		if (timesEach || index + 1 == _passes.size())
			vkCmdWriteTimestamp(_commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, _times, index + 1);
	}
	Check(vkEndCommandBuffer(_commands), "vkEndCommandBuffer");
}

void Lab::Submit(const void* next)
{
	VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO, next};
	submit.commandBufferCount = 1;
	submit.pCommandBuffers = &_commands;
	Check(vkQueueSubmit(_queue, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit");
	Check(vkQueueWaitIdle(_queue), "vkQueueWaitIdle");
}

void Lab::Run(std::istream& line)
{
	double milliseconds;
	int withCounters = 0, timesEach = 1;
	line >> milliseconds >> withCounters >> timesEach;
	Record(VK_NULL_HANDLE, timesEach != 0);
	using Clock = std::chrono::steady_clock;
	const auto elapsed = [](Clock::time_point since)
	{
		return std::chrono::duration<double, std::milli>(Clock::now() - since).count();
	};
	// The GPU needs a while until its clock is up
	for (const auto start = Clock::now(); elapsed(start) < milliseconds / 3;)
		Submit(nullptr);
	std::vector<std::vector<double>> times(_passes.size() + 1);
	for (const auto start = Clock::now(); elapsed(start) < milliseconds || times[0].size() < 5;)
	{
		Submit(nullptr);
		std::vector<uint64_t> ticks(_passes.size() + 1);
		for (uint32_t index = 0; index < ticks.size(); index += timesEach || index > 0 ? 1 : ticks.size() - 1)
			Check(vkGetQueryPoolResults(_device, _times, index, 1, 8, &ticks[index], 8,
				VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT), "vkGetQueryPoolResults");
		const double period = _properties.limits.timestampPeriod;
		for (size_t index = 0; index < _passes.size(); ++index)
			times[index].push_back(static_cast<double>(ticks[index + 1] - ticks[index]) * period / 1e6);
		times.back().push_back(static_cast<double>(ticks.back() - ticks[0]) * period / 1e6);
	}
	for (size_t index = 0; index < times.size(); ++index)
	{
		if (!timesEach && index < _passes.size())
			continue;
		std::ranges::sort(times[index]);
		const char* const name = index < _passes.size() ? _passes[index].pipeline.c_str() : "total";
		std::printf("time %s %.4f %.4f\n", name, times[index][times[index].size() / 2], times[index][0]);
	}
	if (withCounters && _hasCounters)
		ReadCounters();
}

void Lab::ReadCounters()
{
	uint32_t count = 0;
	const auto enumerate = Get<PFN_vkEnumeratePhysicalDeviceQueueFamilyPerformanceQueryCountersKHR>(
		"vkEnumeratePhysicalDeviceQueueFamilyPerformanceQueryCountersKHR");
	enumerate(_physical, 0, &count, nullptr, nullptr);
	std::vector<VkPerformanceCounterKHR> all(count, {VK_STRUCTURE_TYPE_PERFORMANCE_COUNTER_KHR});
	std::vector<VkPerformanceCounterDescriptionKHR> texts(
		count, {VK_STRUCTURE_TYPE_PERFORMANCE_COUNTER_DESCRIPTION_KHR});
	enumerate(_physical, 0, &count, all.data(), texts.data());
	std::vector<uint32_t> indices;
	// GPU Busy is 100 %, and shows by how much the driver's percentages are off
	for (const char* wanted : {"GPU Busy", "EU Stall", "EU Thread Occupancy", "EU FPU0 Pipe Active",
		"EU FPU1 Pipe Active", "EU Send Pipe Active", "L3 Accesses"})
	{
		for (uint32_t index = 0; index < count; ++index)
		{
			if (std::strcmp(texts[index].name, wanted) == 0)
			{
				indices.push_back(index);
				break;
			}
		}
	}
	const VkQueryPoolPerformanceCreateInfoKHR performance{VK_STRUCTURE_TYPE_QUERY_POOL_PERFORMANCE_CREATE_INFO_KHR,
		nullptr, 0, static_cast<uint32_t>(indices.size()), indices.data()};
	uint32_t rounds = 0;
	Get<PFN_vkGetPhysicalDeviceQueueFamilyPerformanceQueryPassesKHR>(
		"vkGetPhysicalDeviceQueueFamilyPerformanceQueryPassesKHR")(_physical, &performance, &rounds);
	const uint32_t queries = static_cast<uint32_t>(_passes.size());
	const VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, &performance, 0,
		VK_QUERY_TYPE_PERFORMANCE_QUERY_KHR, queries, 0};
	VkQueryPool pool;
	Check(vkCreateQueryPool(_device, &info, nullptr, &pool), "vkCreateQueryPool");
	vkResetQueryPool(_device, pool, 0, queries);
	const VkAcquireProfilingLockInfoKHR lock{
		VK_STRUCTURE_TYPE_ACQUIRE_PROFILING_LOCK_INFO_KHR, nullptr, 0, 1'000'000'000};
	Check(Get<PFN_vkAcquireProfilingLockKHR>("vkAcquireProfilingLockKHR")(_device, &lock), "vkAcquireProfilingLockKHR");
	Record(pool, true);
	for (uint32_t round = 0; round < rounds; ++round)
	{
		const VkPerformanceQuerySubmitInfoKHR next{VK_STRUCTURE_TYPE_PERFORMANCE_QUERY_SUBMIT_INFO_KHR, nullptr, round};
		Submit(&next);
	}
	for (uint32_t query = 0; query < queries; ++query)
	{
		std::vector<VkPerformanceCounterResultKHR> results(indices.size());
		const size_t bytes = results.size() * sizeof results[0];
		Check(vkGetQueryPoolResults(_device, pool, query, 1, bytes, results.data(), bytes, 0), "reading the counters");
		std::printf("counters %s", _passes[query].pipeline.c_str());
		double busy = 1;
		for (size_t index = 0; index < indices.size(); ++index)
		{
			const VkPerformanceCounterKHR& counter = all[indices[index]];
			const VkPerformanceCounterResultKHR& result = results[index];
			const bool isFloat = counter.storage == VK_PERFORMANCE_COUNTER_STORAGE_FLOAT32_KHR;
			double value = isFloat ? result.float32 : static_cast<double>(result.uint64);
			if (index == 0)
				busy = value;
			if (counter.unit == VK_PERFORMANCE_COUNTER_UNIT_PERCENTAGE_KHR)
				value *= 100 / busy;
			std::printf("; %s=%.4g", texts[indices[index]].name, value);
		}
		std::printf("\n");
	}
	Get<PFN_vkReleaseProfilingLockKHR>("vkReleaseProfilingLockKHR")(_device);
}

void Lab::Dump(std::istream& line)
{
	std::string name, path;
	std::streamsize bytes;
	line >> name >> bytes >> path;
	std::ofstream(path, std::ios::binary).write(_buffers.at(name).mapped, bytes);
}

int main()
{
	Lab lab;
	for (std::string text; std::getline(std::cin, text);)
	{
		std::istringstream line(text);
		std::string command;
		line >> command;
		if (command == "buffer")
			lab.AddBuffer(line);
		else if (command == "pipeline")
			lab.AddPipeline(line);
		else if (command == "pass" || command == "beside")
			lab.AddPass(line, command == "pass");
		else if (command == "run")
			lab.Run(line);
		else if (command == "dump")
			lab.Dump(line);
	}
	std::fflush(stdout);
	std::_Exit(0);
}
