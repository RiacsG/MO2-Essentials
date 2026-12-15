#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

class ModListView;

namespace Utils {

void modListLayoutChanged(ModListView& view);

void lockAbovePosition(ModListByPriorityProxy& view, int parentIndex, int row);

template <typename T, typename R> inline void* void_cast(R(T::* f)) {
	union {
		R(T::* pf);
		void* p;
	};
	pf = f;
	return p;
}

class Injector {
public:
	static bool install(void* src, void* buffer, size_t size);
	static bool installJmp(void* src, void* dst);
	static bool uninstall(void* src);

	static const std::map<void*, std::vector<std::byte>>& data();

public:
	Injector() = delete;
	~Injector() = delete;
};

} // namespace Utils
