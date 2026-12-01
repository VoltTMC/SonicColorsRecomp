# A7t — Target Creation and Replacement

## Lifecycle

1. Backend allocates colour/depth images (existing Vulkan EFB path).
2. `PublishPrimary` fills AttachmentRefs (`acquired=1`) and publishes both into the live attachment table (transactional with `CurrentPrimary`).
3. Vulkan binds exact refs → `Img*` (`BindAttachmentBackend`).
4. `SealPrimary` / packet assemble interns an immutable `Target*`.
5. Replacement: new `PublishPrimary` invalidates prior attachment generations; old sealed targets keep their refs but `LookupAttachment` misses.
6. `ClearPrimary` + clear backend binds on shutdown before `DestroyImg`.

Failed seals never publish a partial target (`SealTarget` requires live acquired attachments).
