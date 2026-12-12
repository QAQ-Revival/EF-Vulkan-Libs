struct SetShape {
    VkDevice device{};
    VkDescriptorSetLayout replica{};
    std::vector<VkDescriptorSetLayoutBinding> bindings;
    u32 dynamicCount{};
    ~SetShape() { if (replica) api.DestroyDescriptorSetLayout(device,replica,nullptr); }
};
struct Descriptor {
    VkDescriptorBufferInfo buffer{};
    VkDescriptorImageInfo image{};
    VkBufferView texel{};
};
struct GameSet {
    VkDescriptorPool pool{};
    std::shared_ptr<SetShape> shape;
    std::map<std::pair<u32,u32>,Descriptor> values;
};
struct UseSet {
    VkDescriptorSet set{};
    std::vector<u32> offsets;
};
struct DescriptorState {
    struct ImageInfo {
        u32 width,height,mips,format,hash{};
    };
    std::unordered_map<VkImage,ImageInfo> images;
    std::unordered_map<VkImageView,VkImage> imageViews;
    std::unordered_map<VkShaderModule,ef::Interface> shaders;
    std::unordered_map<VkDescriptorSetLayout,std::shared_ptr<SetShape>> shapes;
    std::unordered_map<VkDescriptorSet,GameSet> sets;
    std::unordered_map<VkDescriptorUpdateTemplate,std::vector<VkDescriptorUpdateTemplateEntry>> templates;
};
struct PipelineLayout {
    VkDevice d{};
    VkPipelineLayout layout{};
    ~PipelineLayout() { if (layout) api.DestroyPipelineLayout(d,layout,nullptr); }
};
