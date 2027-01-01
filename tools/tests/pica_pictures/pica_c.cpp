// tools/tests/pica_host (C++) for the cases, which are C: one GPU, its memory and its registers.
#include "tools/tests/pica_host/pica.hpp"

#include <cstdio>

static pica::Memory *memory;
static pica::Gpu *gpu;

extern "C" {
void chip_open(void)
{
	delete gpu;
	delete memory;
	memory = new pica::Memory;
	gpu = new pica::Gpu(*memory);
}

void chip_map(uint32_t address, void *bytes, uint32_t size)
{
	memory->map(address, bytes, size);
}

void chip_write(uint32_t reg, uint32_t value)
{
	gpu->write(reg, value);
}

// a job of the GSP's queue (libctru, gx.c): a command list, a fill, a transfer or a copy
bool chip_job(const uint32_t words[8])
{
	return gpu->job(*reinterpret_cast<const uint32_t(*)[8]>(words));
}

// what the draws needed and this GPU lacks, and the rules of the caches that they broke: "" for nothing
const char *chip_wrong(void)
{
	static std::string all;
	all.clear();
	for (const auto *list : {&gpu->missing(), &gpu->broken()}) {
		for (const std::string &line : *list) {
			all += line + "; ";
		}
	}
	return all.c_str();
}
}
