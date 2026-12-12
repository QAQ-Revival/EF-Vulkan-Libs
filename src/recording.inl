// Owned by a command buffer until its next successful begin, or until its
// pool is reset or destroyed. Queue presentation does not imply completion.
struct Page {
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    unsigned char *ptr{};
    size_t capacity{}, used{};
    ef::UploadRanges ranges;
};
struct Recording {
    struct Snapshot {std::weak_ptr<ef::Data> source;Bound bound;};
    std::map<std::tuple<const ef::Data *,uint64_t,size_t,size_t,size_t>,Snapshot> snapshots;
    struct Bank {VkDescriptorPool pool{};u32 remaining{};};
    std::unordered_map<VkDescriptorSetLayout,Bank> setPools;
    std::vector<std::shared_ptr<void>> pins;
    std::vector<Page> pages;
    std::vector<VkDescriptorPool> descriptors;
};
