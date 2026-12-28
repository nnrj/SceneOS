# 内核堆

内核头文件 `<scene/heap.h>`。这是高半区共享的字节分配器，虚拟地址连续。
需要连续物理帧的调用方请使用[物理分配器](physical.md)。

- `scene_heap_init()` 在分页初始化后串行调用。映射最初四页，成功后拒绝重复初始化。
- `scene_heap_allocate(size, alignment)` 请求非零字节数和以字节为单位的 2 的幂对齐。
  返回块起点，不保证清零。无效参数、超出空间或映射失败均返回空指针。
  一次扩容失败会撤销其全部新映射，保留原块及已有映射。
- `scene_heap_free(ptr)` 仅接受存活分配的精确起点，成功返回 `true`。
  空指针、内部地址和未复用前的重复释放返回 `false`。释放后指针失效，
  整页空闲的堆尾可能立即取消映射。
- `scene_heap_committed_pages()` 报告当前已映射的堆页数。
  `scene_heap_allocated_bytes()` 累计使用中的块大小，含对齐填充和无法拆分的余量，
  不含块头。两个读数分别取样。

`SCENE_HEAP_BASE` 起始的 `SCENE_HEAP_CAPACITY` 字节由堆使用，其他模块
不得占用。总容量 16 MiB，包含元数据。保留 `SCENE_HEAP_INITIAL_PAGES` 页。
每次操作持有可嵌套的内存锁，BSP 同时禁止工作线程抢占。保持调用者已有的
保护深度和中断状态。允许[不同处理器](cpu.md)在完成所有权交接后释放对象。
调用方负责跨线程使用期间的所有权。禁止在中断、NMI 或异常处理器中调用。

## 固定大小对象

头文件 `<scene/slab.h>`。在稳定地址初始化一个缓存，例如
`static struct scene_slab_cache tasks = SCENE_SLAB_CACHE(struct task);`。
每个缓存只保存一种类型。禁止复制正在使用的缓存、修改其字段或提前销毁。

- `scene_slab_allocate(&tasks)` 返回按类型对齐且已清零的对象。对象和页头
  必须能装入一个 4 KiB 页。大小或对齐无效、放不下或无可用页时返回空指针。
- `scene_slab_free(&tasks, object)` 验证对象起点、所属缓存和存活位。释放成功
  返回 `true`。最后一个对象释放后整页立即归还，缓存本身仍可再次使用。
- `scene_slab_stats()` 一次读取所有缓存的活动页数 `pages` 和存活对象数
  `objects`。这部分用量单独统计，不计入内核堆。并发和调用上下文限制同堆。
