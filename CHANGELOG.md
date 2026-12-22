# Changelog

## 0.2.0 (2026-12-22)

### Upgrading from 0.1

Upgrading replaces the scheduler Pod. Applications that started before the
upgrade use the old libnvshare, which exits when it loses the scheduler.
Restarting their containers is not enough: they keep the old version's mounts,
whose libnvshare is gone, so they run without nvshare. Delete those Pods, so
that they are recreated with the new version, or upgrade when no nvshare
workloads are running. Applications started after the upgrade keep running
when the scheduler restarts, and reconnect to it.

If the old device plugin Pod was deleted without running its preStop hook,
e.g. force-deleted, the node keeps its mount of the old library at
`/var/run/nvshare/libnvshare.so`. Unmount it
(`umount /var/run/nvshare/libnvshare.so`) or reboot the node.

### Changes

- On Kubernetes, applications reconnect to a restarted scheduler: Pods get the scheduler socket's directory, instead of the socket itself, which a restarted scheduler replaces. The device plugin now puts `libnvshare.so` on the node in `/var/run/nvshare-lib`, outside that directory: update custom manifests to match.
- On Kubernetes, Pods that request `nvshare.com/gpu` get the GPU also with NVIDIA container toolkits that use CDI: these set `NVIDIA_VISIBLE_DEVICES` to `void` in nvshare's device plugin, which passed that on instead of the GPU's UUID.
- Applications whose threads allocate and free GPU memory at the same time no longer crash or hang nvshare's bookkeeping of their memory, and together can no longer allocate more than nvshare allows.
- The free GPU memory nvshare reports to an application no longer includes memory it has already allocated. Applications that size their caches by it, like vLLM, asked for more than nvshare lets them allocate and failed to start. With `NVSHARE_ENABLE_SINGLE_OVERSUB=1`, it still reports all of the GPU's memory but the reserve, so that such applications can grow past it.
- Log messages start with their time in UTC, to the millisecond: `[NVSHARE][2026-12-01T08:32:05.123Z][INFO]: ...` (#1).
- Starting an application no longer hangs when the scheduler accepts its connection but doesn't answer, e.g. when it's stopped, or when nvshare hits a fatal error while the application holds a lock its exit handlers need, e.g. Python's GIL (#30).
- CUDA graphs that copy GPU memory to the host have copied all of it once their stream is synced. Because nvshare makes GPU memory managed, they hit an NVIDIA driver bug that let the sync return before the copy had landed.
- Applications keep running when the scheduler isn't running or stops, instead of exiting, and go back to it once it's back. See `docs/advanced-usage.md`.
- The scheduler survives clients that disconnect, also several at once: it no longer dies of `SIGPIPE` or uses freed memory when it removes them (#30).
- Copies of GPU memory to the host are several times faster: they go through a buffer of regular GPU memory instead of from managed memory, which the driver copies slowly, especially across NUMA nodes (`NVSHARE_DISABLE_BOUNCE_COPIES`). The slow copies made Ollama decode up to 26% slower.
- An idle application gives the GPU back once it has submitted no work for 5 seconds (`NVSHARE_EARLY_RELEASE_SECONDS`) and its work has finished. It no longer gives it back while its work still runs or a launch is under way, or keeps it because NVML shows other processes using the GPU, and checking no longer delays its launches. nvshare no longer uses NVML.
- Memsets, 2D/3D, peer, array and batched copies, prefetches, discards and decompressions wait for the GPU lock too.
- Looking up a driver function that the driver lacks now finds nothing, like without nvshare, so applications can fall back to what the driver has (#18).
- Fix `cudaGetDriverEntryPoint()` with CUDA 12 runtimes: it now reports a missing symbol through its status, like without nvshare, instead of failing.
- Applications built for the per-thread default stream (e.g., `nvcc --default-stream per-thread`) keep it under nvshare, and their launches and copies wait for the GPU lock.
- Fix crashes of applications that use CUDA graphs, such as Ollama and PyTorch, and make graph launches wait for the GPU lock like kernel launches (#28).
- Make kernels launched with `cuLaunchKernelEx()` or `cuLaunchCooperativeKernel()` wait for the GPU lock too.
- Fix a deadlock at startup with drivers whose `cuInit()` looks up its own symbols (#27).
- `nvsharectl` no longer prints its usage after successful commands (#3).
- The scheduler exits cleanly on `SIGTERM` and `SIGINT` and removes its socket.
- The scheduler no longer takes the GPU lock away from a client that is alone on the GPU.
- The scheduler checks the socket path length before creating its directory.
- Allow overriding the socket directory with `NVSHARE_SOCK_DIR` (default: `/var/run/nvshare`).
- Update the device plugin's gRPC and x/net dependencies (security fixes) and build it with Go 1.26.
- Base the scheduler image and the libnvshare runtime image on Ubuntu 24.04.
- Add `make test` (no GPU needed), `make test-gpu` and `make test-k8s`.
- Report the version: `nvsharectl --version`, and at startup in the scheduler and client logs.

## 0.1.1 (2024-01-29)

- Support CUDA 12.

## 0.1 (2023-06-02)

- Initial release.
