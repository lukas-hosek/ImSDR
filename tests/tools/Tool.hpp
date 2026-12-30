// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

// What the tools have in common that run one routine over the samples on stdin and write the result to stdout, both as
// raw binary data:
//
//     <tool> <routine> [name=value]...
//
// The Python tests compare the result with a numpy reference, see tests/conftest.py.

#include <charconv>
#include <complex>
#include <cstddef>
#include <cstdio>
#include <exception>
#include <map>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace tools
{

class Arguments final
{
public:
	explicit Arguments(std::span<char* const> arguments)
	{
		for (const std::string_view argument : arguments)
		{
			const size_t separator = argument.find('=');
			if (separator == std::string_view::npos)
				throw std::runtime_error("not name=value: " + std::string(argument));
			_values.emplace(argument.substr(0, separator), argument.substr(separator + 1));
		}
	}

	bool Has(const std::string& name) const { return _values.contains(name); }

	std::string Text(const std::string& name) const
	{
		const auto found = _values.find(name);
		if (found == _values.end())
			throw std::runtime_error("missing argument: " + name);
		return found->second;
	}

	double Number(const std::string& name) const
	{
		const std::string text = Text(name);
		double value = 0;
		if (std::from_chars(text.data(), text.data() + text.size(), value).ec != std::errc())
			throw std::runtime_error("not a number: " + name + "=" + text);
		return value;
	}

	int Integer(const std::string& name) const { return static_cast<int>(Number(name)); }

private:
	std::map<std::string, std::string> _values;
};

// In blocks of any length, so that the tests can check that a routine carries its state from one to the next
template <class Sample>
std::vector<Sample> ReadBlock(size_t length)
{
	std::vector<Sample> block(length);
	block.resize(std::fread(block.data(), sizeof(Sample), length, stdin));
	return block;
}

// Everything on stdin
template <class Sample>
std::vector<Sample> ReadAll()
{
	std::vector<Sample> all;
	for (auto block = ReadBlock<Sample>(1 << 20); !block.empty(); block = ReadBlock<Sample>(1 << 20))
		all.insert(all.end(), block.begin(), block.end());
	return all;
}

template <class Sample>
void WriteBlock(std::span<const Sample> samples)
{
	if (std::fwrite(samples.data(), sizeof(Sample), samples.size(), stdout) != samples.size())
		throw std::runtime_error("can't write to stdout");
}

using Complex = std::complex<float>;

// Calls process(block) for every block on stdin
template <class Sample, class Process>
void ForEachBlock(const Arguments& arguments, Process&& process)
{
	const size_t blockLength = static_cast<size_t>(arguments.Integer("block"));
	for (auto block = ReadBlock<Sample>(blockLength); !block.empty(); block = ReadBlock<Sample>(blockLength))
		process(block);
}

using Routine = void (*)(const Arguments& arguments);
using Routines = std::map<std::string_view, Routine>;

// The tool's main()
inline int RunRoutine(const Routines& routines, std::span<char* const> commandLine)
{
	const auto routine = commandLine.size() > 1 ? routines.find(commandLine[1]) : routines.end();
	if (routine == routines.end())
	{
		std::fprintf(stderr, "usage: %s <routine> [name=value]...\nroutines:", commandLine[0]);
		for (const auto& [name, function] : routines)
			std::fprintf(stderr, " %.*s", static_cast<int>(name.size()), name.data());
		std::fprintf(stderr, "\n");
		return 2;
	}
	try
	{
		routine->second(Arguments(commandLine.subspan(2)));
	}
	catch (const std::exception& error)
	{
		std::fprintf(stderr, "%s\n", error.what());
		return 1;
	}
	return 0;
}

} // namespace tools
