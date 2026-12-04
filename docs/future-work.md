# Future Work

## Sharing

- Support multiple GPUs per node. `nvshare-scheduler` keeps one lock and one
  queue for the whole node.
- Detect thrashing automatically, and switch the scheduler on or off
  accordingly.
- Migrate applications between GPUs of a node, and between nodes.

## Memory

- Memory that applications allocate through functions nvshare doesn't
  intercept is not swapped out or counted. PyTorch does so with
  `PYTORCH_CUDA_ALLOC_CONF=expandable_segments:True` (`cuMemCreate`,
  `cuMemMap`) and `backend:cudaMallocAsync` (`cuMemAllocAsync`, memory pools).
- Make the memory nvshare reserves for CUDA contexts (1.5 GiB) configurable,
  or proportional to the GPU's memory: on small GPUs it is a large share.
- Applications with more than one CUDA context: when giving up the GPU,
  nvshare only waits for the work of the first one.

## Copies

- Bounce copies only where they pay off. They are slower for copies of 16 to
  56 KiB from a single thread on the GPU's NUMA node (up to 1.8x, a few
  microseconds per copy), and faster at every size from 16 KiB with several
  threads copying or on another NUMA node (up to 16x). Bounce from 64 KiB only
  when the copying thread is on the GPU's node and no other copy is in
  flight, or calibrate the threshold once per GPU.
- Reduce the overhead of each bounced copy, e.g. by keeping track of nvshare's
  own managed memory instead of asking the driver about each source.
- Make `cuGraphUpload` wait for the GPU lock.

## Robustness

- A child forked while another thread holds one of nvshare's locks hangs if
  it uses them.
- `nvsharectl -T 0` is ignored, and the scheduler accepts any time quantum,
  including 0.
- While the scheduler is gone, each application logs a failed attempt every
  second with `NVSHARE_DEBUG=1`. Log once per outage, and add the process ID
  to log lines.
