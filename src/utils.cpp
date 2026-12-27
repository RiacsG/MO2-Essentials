#include "utils.h"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <mo.h>

#include "settings.h"
#include "hierarchy.h"
#include <algorithm>
#include "debugtrace.h"

namespace Utils {

static std::map<void*, std::vector<std::byte>> s_data;

void modListLayoutChanged(ModListView& view) {
	MO2_TRACE_SCOPE("modListLayoutChanged");
	if (view.m_sortProxy->sourceModel() == view.m_byPriorityProxy) {
		class LayoutChangeable : public ModList {
		public:
			void changeLayout() {
				layoutAboutToBeChanged();
				layoutChanged();
			};
		};
		static_cast<LayoutChangeable*>(view.m_core->modList())->changeLayout();
	}
}

void lockAbovePosition(ModListByPriorityProxy& priorityProxy, int parentIndex, int row) {
	ModListByPriorityProxy::TreeItem* item = nullptr;
	if (0 <= parentIndex) {
		item = priorityProxy.m_IndexToItem.at(parentIndex).get();
	} else {
		item = &priorityProxy.m_Root;
	}
	if (row == 0 || item->children.size() == 0)
		item = nullptr;
	else if (row < 0 || item->children.size() <= row)
		item = item->children[item->children.size() - 1];
	else
		item = item->children[row - 1];
	while (item && item->mod->isSeparator()) {
		auto maxSize = SubSeparator::getMaxSize(item->mod);
        const int direct = SubSeparator::Hierarchy::liveDepth > 1 && SubSeparator::getNest(item->mod) > 0
            ? static_cast<int>(std::count_if(item->children.begin(), item->children.end(),
                [](const auto* child) { return child->mod && !child->mod->isSeparator(); }))
            : static_cast<int>(item->children.size());
        SubSeparator::setMaxSize(item->mod, 0 <= maxSize ? maxSize : direct);
		if (item->children.size() == 0)
			break;
		item = item->children[item->children.size() - 1];
	}
}

bool Injector::install(void* src, void* dst, size_t size) {
	if (s_data.contains(src)) {
		if (!uninstall(src)) {
			return false;
		}
	}

	DWORD old;
	bool ret = VirtualProtect(src, size, PAGE_EXECUTE_READWRITE, &old);
	if (ret) {
		auto& buffer = (*s_data.emplace(src, size).first).second;
		memcpy(buffer.data(), src, size);
		memcpy(src, dst, size);
		ret = VirtualProtect(src, size, old, &old);
	}
	return ret;
}

bool Injector::installJmp(void* src, void* dst) {
#pragma pack(push, 1)
	struct Assembly {
		std::byte movabs{0x48};
		std::byte rax_1{0xb8};
		void* dst;
		std::byte jmp{0xff};
		std::byte rax_2{0xe0};

		Assembly(void* dst) : dst(dst) {}
	};
	static_assert(sizeof(Assembly) == 12);
#pragma pack(pop)
	Assembly assembly(dst);
	return install(src, &assembly, sizeof(Assembly));
}

bool Injector::uninstall(void* src) {
	auto node = s_data.extract(src);
	if (node.empty()) {
		return true;
	}

	auto& buffer = node.mapped();
	DWORD old;
	bool ret = VirtualProtect(src, buffer.size(), PAGE_EXECUTE_READWRITE, &old);
	if (ret) {
		memcpy(src, buffer.data(), buffer.size());
		ret = VirtualProtect(src, buffer.size(), old, &old);
	}
	return ret;
}

const std::map<void*, std::vector<std::byte>>& Injector::data() { return s_data; }

} // namespace Utils
