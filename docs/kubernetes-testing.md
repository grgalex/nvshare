# Testing on Kubernetes

`make test-k8s` runs pairs of test Pods (`tests/kubernetes/manifests`) on the
cluster `kubectl` is configured for, and checks that both Pods of each pair
finish and share the GPU through `nvshare-scheduler`. The cluster must run
NVIDIA's device plugin and `nvshare` (`kubernetes/manifests`). Pick the pairs
with `K8S_WORKLOADS`, e.g. `make test-k8s K8S_WORKLOADS=pytorch-small`.

## A Test Cluster on a Docker Host

On a host with a GPU, Docker and the NVIDIA Container Toolkit, you can run a
throwaway single-node k3s cluster in a container that gets a GPU with
`--gpus`, without changing the host's Docker configuration.

1. Build the node image from this `Dockerfile`:

      ```dockerfile
      ARG K3S_TAG=v1.36.7-k3s1
      FROM rancher/k3s:${K3S_TAG} AS k3s

      FROM ubuntu:24.04
      RUN apt-get update && \
          apt-get install -y --no-install-recommends ca-certificates curl gnupg iptables iproute2 && \
          curl -fsSL https://nvidia.github.io/libnvidia-container/gpgkey | \
              gpg --dearmor -o /usr/share/keyrings/nvidia-container-toolkit-keyring.gpg && \
          curl -fsSL https://nvidia.github.io/libnvidia-container/stable/deb/nvidia-container-toolkit.list | \
              sed 's#deb https://#deb [signed-by=/usr/share/keyrings/nvidia-container-toolkit-keyring.gpg] https://#' \
              > /etc/apt/sources.list.d/nvidia-container-toolkit.list && \
          apt-get update && apt-get install -y --no-install-recommends nvidia-container-toolkit && \
          rm -rf /var/lib/apt/lists/*
      COPY --from=k3s /bin /opt/k3s/bin
      ENV PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:/opt/k3s/bin:/opt/k3s/bin/aux
      VOLUME ["/var/lib/kubelet", "/var/lib/rancher/k3s", "/var/lib/cni", "/var/log"]
      # Pods' Bidirectional mounts need the node's mounts shared
      ENTRYPOINT ["/bin/sh", "-c", "mount --make-rshared / && exec /opt/k3s/bin/k3s \"$@\"", "--"]
      CMD ["server"]
      ```

      ```bash
      docker build -t nvshare-k3s-node .
      ```

2. Start the node with GPU 0, with the NVIDIA runtime as k3s's default, and
   get its kubeconfig:

      ```bash
      docker run -d --name nvshare-k3s --hostname nvshare-k3s --privileged --gpus device=0 \
          --tmpfs /run --tmpfs /var/run nvshare-k3s-node \
          server --default-runtime=nvidia --disable=traefik --disable=metrics-server
      until docker exec nvshare-k3s test -f /etc/rancher/k3s/k3s.yaml; do sleep 2; done
      ip=$(docker inspect -f '{{.NetworkSettings.IPAddress}}' nvshare-k3s)
      docker exec nvshare-k3s cat /etc/rancher/k3s/k3s.yaml | \
          sed "s#https://127.0.0.1:6443#https://$ip:6443#" > kubeconfig
      export KUBECONFIG=$PWD/kubeconfig
      until kubectl get node nvshare-k3s; do sleep 2; done
      kubectl wait --for=condition=Ready node/nvshare-k3s --timeout=120s
      ```

3. Deploy NVIDIA's device plugin:

      ```bash
      kubectl apply -f https://raw.githubusercontent.com/NVIDIA/k8s-device-plugin/v0.20.2/deployments/static/nvidia-device-plugin.yml
      ```

4. Build `nvshare` from this repository, load it into the node and deploy it:

      ```bash
      for c in libnvshare scheduler device_plugin; do
          docker build -f Dockerfile.$c -t localhost/nvshare:$c-dev .
          docker save localhost/nvshare:$c-dev | docker exec -i nvshare-k3s ctr -n k8s.io images import -
      done
      for f in nvshare-system nvshare-system-quotas scheduler device-plugin; do
          sed -E 's#docker.io/grgalex/nvshare:libnvshare-v[^ ]*#localhost/nvshare:libnvshare-dev#;
                  s#docker.io/grgalex/nvshare:nvshare-scheduler-v[^ ]*#localhost/nvshare:scheduler-dev#;
                  s#docker.io/grgalex/nvshare:nvshare-device-plugin-v[^ ]*#localhost/nvshare:device_plugin-dev#' \
              kubernetes/manifests/$f.yaml | kubectl apply -f -
      done
      kubectl -n nvshare-system rollout status ds/nvshare-device-plugin
      ```

5. Run the tests:

      ```bash
      make test-k8s
      ```

6. Delete the cluster:

      ```bash
      docker rm -f nvshare-k3s
      ```
