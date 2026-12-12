struct SurfaceSlot {
    VkImage image{};
    VkImageView view{};
    VkFramebuffer framebuffer{};
    VkCommandPool pool{};
    VkCommandBuffer command{};
    VkSemaphore ready{};
    VkFence complete{};
    VkDescriptorPool descriptorPool{};
    std::vector<VkDescriptorSet> sets;
    u32 recordedFrame{};
    bool submitted{};
};
struct Surface {
    VkFormat format{};
    VkExtent2D extent{};
    VkRenderPass pass{};
    VkDescriptorSetLayout descriptors{};
    VkPipelineLayout layout{};
    VkSampler sampler{};
    std::vector<SurfaceSlot> slots;
    std::map<std::pair<fs::path,fs::path>,VkPipeline> pipelines;
    u32 family=UINT32_MAX;
    bool failed{};
};
