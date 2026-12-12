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
struct PassTargets {
    struct Slot { u32 attachment=VK_ATTACHMENT_UNUSED,format{}; };
    std::array<Slot,9> slots{};
    u32 colors{};
    bool depth{},known{};
};
struct Framebuffer {
    VkExtent2D extent{};
    std::vector<VkImageView> views;
};
struct DescriptorState {
    struct Fragment {
        std::vector<u32> original;
        std::map<u32,VkShaderModule> variants;
    };
    std::unordered_map<VkShaderModule,Fragment> fragments;
    struct ImageInfo {
        u32 width,height,mips,format,hash{};
        uint64_t serial{};
    };
    std::unordered_map<VkImage,ImageInfo> images;
    struct ViewInfo { VkImage image; u32 format,level; uint64_t serial; };
    std::unordered_map<VkImageView,ViewInfo> imageViews;
    std::unordered_map<VkRenderPass,std::vector<PassTargets>> passes;
    std::unordered_map<VkFramebuffer,std::shared_ptr<Framebuffer>> frames;
    std::unordered_map<VkShaderModule,ef::Interface> shaders;
    std::unordered_map<VkDescriptorSetLayout,std::shared_ptr<SetShape>> shapes;
    std::unordered_map<VkDescriptorSet,GameSet> sets;
    std::unordered_map<VkDescriptorUpdateTemplate,std::vector<VkDescriptorUpdateTemplateEntry>> templates;
};
struct PipelineLayout {
    VkDevice d{};
    VkPipelineLayout layout{};
    VkPipelineLayout extended{};
    u32 extras{};
    ~PipelineLayout() {
        if (extended) api.DestroyPipelineLayout(d,extended,nullptr);
        if (layout) api.DestroyPipelineLayout(d,layout,nullptr);
    }
};
