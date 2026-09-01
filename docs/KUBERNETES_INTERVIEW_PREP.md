# SENTINELFS KUBERNETES INTERVIEW PREPARATION GUIDE

This document details the container orchestration design of SentinelFS. It covers core Kubernetes architectures, StatefulSets, headless services, PV/PVC storage mechanics, Prometheus service discovery, and everything you need to explain during system design and DevOps interviews.

---

## 1. Kubernetes Orchestration Architecture

SentinelFS uses Kubernetes to manage a highly available, replicated storage cluster. The deployment architecture consists of:

```
                          +-------------------------------------------------+
                          |               Kubernetes Cluster                |
                          +-------------------------------------------------+
                             /                             |             \
                            /                              |              \
                           v                               v               v
               +-----------------------+       +---------------------+   +---------------------+
               |   master-service      |       |    prometheus       |   |   grafana-service   |
               | (ClusterIP Load Bal.) |       |  (NodePort: 30090)  |   |  (NodePort: 30300)  |
               +-----------------------+       +---------------------+   +---------------------+
                     /      |      \                        |
                    v       v       v                       v
               +-----------------------+       +---------------------+
               |    master-headless    |       |   dns_sd_configs    |
               |   (clusterIP: None)   | <==== |  (Scrapes pod IPs)  |
               +-----------------------+       +---------------------+
                 /         |         \
                v          v          v
          +----------+ +----------+ +----------+
          | master-0 | | master-1 | | master-2 |
          +----------+ +----------+ +----------+
          | PVC data | | PVC data | | PVC data |
          |  (1Gi)   | |  (1Gi)   | |  (1Gi)   |
          +----------+ +----------+ +----------+
```

---

## 2. StatefulSet vs. Deployment: The Storage Engine Dilemma

When designing distributed databases or filesystems in Kubernetes, standard **Deployments** are not suitable. Instead, we use **StatefulSets**.

### Why Deployments Fail for Stateful Clusters
*   **Ad-hoc Identities:** Pods in a Deployment have random, non-ordered hashes as suffixes (e.g., `master-x7y8z`). If rescheduled, they receive a completely new name.
*   **Shared Storage Limitation:** Deployments typically share the same persistent volumes, which is highly problematic for consensus engines (like Raft) where each node needs its own private LevelDB workspace.
*   **Unpredictable DNS:** You cannot target a specific pod in a Deployment because there is no static, individual network address.

### The StatefulSet Solution in SentinelFS
In [master-statefulset.yaml](file:///c:/Users/Gunavardhan/SentinelFS/deploy/kubernetes/master-statefulset.yaml) and [chunk-statefulset.yaml](file:///c:/Users/Gunavardhan/SentinelFS/deploy/kubernetes/chunk-statefulset.yaml), we implement StatefulSets because they guarantee:

1.  **Stable, Ordered Network IDs:**
    *   Pods are created sequentially (`master-0`, `master-1`, `master-2`).
    *   Names are persistent. If `master-1` crashes, the replacement pod is guaranteed to be named `master-1`.
2.  **Stable Persistent Storage (Volume Claim Templates):**
    *   StatefulSets contain a `volumeClaimTemplates` section.
    *   Kubernetes automatically provisions a separate **PersistentVolumeClaim (PVC)** for each pod index (e.g., `data-master-0`, `data-master-1`, `data-master-2`).
    *   If `master-1` restarts or is rescheduled onto a different worker node, Kubernetes detaches the storage volume `data-master-1` from the old host and mounts it to the new `master-1` pod. LevelDB data is never lost.
3.  **Graceful Scaling & Rollouts:**
    *   StatefulSets scale down starting from the highest index (e.g., terminating `master-2` first). This protects Raft majorities from dropping multiple nodes simultaneously.

---

## 3. Headless Services & DNS-based Peer Discovery

A standard Kubernetes service allocates a single load-balanced virtual IP (**ClusterIP**). When clients connect to this IP, Kube-proxy redirects the traffic to a random backend Pod.

### Why Raft Consensus Rejects Load Balancers
In Raft, masters must communicate directly with specific peers (e.g., `master-0` must talk directly to `master-1` and `master-2` to exchange terms, heartbeats, and write logs). If requests are load-balanced randomly, Raft connections break.

### The Headless Service Solution (`clusterIP: None`)
To bypass Kube-proxy load balancing, we define a service with `clusterIP: None` (called `master-headless`):

```yaml
apiVersion: v1
kind: Service
metadata:
  name: master-headless
spec:
  ports:
  - port: 50051
    name: rpc
  - port: 50061
    name: raft
  clusterIP: None # <--- Headless Marker
  selector:
    app: master
```

*   **DNS Behavior:** When a headless service is queried via DNS, CoreDNS does not return a single load balancer IP. Instead, it returns an **A Record** (IP address) for every single healthy pod selector matching the service.
*   **Predictable Domain Names:** Kubernetes registers a unique DNS address for each stateful pod index:
    `[pod-name].[service-name].[namespace].svc.cluster.local`
    *   *Example Peer Hostnames:*
        *   `master-0.master-headless.default.svc.cluster.local`
        *   `master-1.master-headless.default.svc.cluster.local`
        *   `master-2.master-headless.default.svc.cluster.local`

---

## 4. How SentinelFS Configures Kubernetes

### 1. Dynamic Config Generation via Hostname Suffix Extraction
Because each master node needs to know its own peer group, we cannot use a static JSON config file in a container image. Instead, we mount a ConfigMap [master-bin-scripts](file:///c:/Users/Gunavardhan/SentinelFS/deploy/kubernetes/master-statefulset.yaml#L35-L90) that runs `start-master.sh` at boot:

```bash
HOSTNAME=$(hostname)                 # e.g., "master-1"
INDEX=${HOSTNAME##*-}                # Extracts "1"
```

1.  The script captures its index (`0`, `1`, or `2`).
2.  It writes a local `/tmp/master.json` configuration file.
3.  It loops through indices `{0..2}`. If index matches its own, it skips it. Otherwise, it appends the peer's headless DNS string as a Raft peer target.
4.  It launches the C++ master process:
    `exec /opt/sentinelfs/sentinelfs_master_server /tmp/master.json`

### 2. Prometheus DNS-based Service Discovery
In [prometheus.yaml](file:///c:/Users/Gunavardhan/SentinelFS/deploy/kubernetes/prometheus.yaml), Prometheus scrapes SentinelFS metric endpoints. Rather than listing every master node IP manually, it scrapes using **DNS Service Discovery (`dns_sd_configs`)**:

```yaml
scrape_configs:
  - job_name: 'sentinelfs-masters'
    dns_sd_configs:
      - names:
          - 'master-headless.default.svc.cluster.local'
        type: 'A'
        port: 9090
```

Prometheus periodically queries CoreDNS for `master-headless.default.svc.cluster.local` to resolve the list of IP addresses, automatically adapting scraping targets when master pods are scaled or rescheduled.

---

## 5. Critical Interview Q&A (Orchestration & DevOps)

### Q1: What is the difference between PersistentVolumes (PV) and PersistentVolumeClaims (PVC)?
*   **PersistentVolume (PV):** A physical storage resource provisioned by a cluster administrator (or dynamically by a storage driver like AWS EBS, GCP PD, or HostPath). It has a lifecycle independent of any individual Pod that uses it.
*   **PersistentVolumeClaim (PVC):** A request for storage by a user/Pod. It defines access modes (e.g., `ReadWriteOnce`) and capacity requirements (e.g., `1Gi`). K8s searches for a matching PV and binds it to the PVC.

### Q2: What are Liveness, Readiness, and Startup Probes? Why are they critical for SentinelFS?
*   **Startup Probe:** Determines if the application in the container has started. LevelDB boot scans on corrupted files can take time; a startup probe prevents Kubernetes from killing the master while it is still initializing.
*   **Liveness Probe:** Checks if the container needs to be restarted (e.g., if the C++ service deadlocks).
*   **Readiness Probe:** Checks if the container is ready to accept client traffic.
    *   *System Design Impact:* For the Master service, the readiness probe should check if the node has completed its Raft startup election and is in a `LEADER` or `FOLLOWER` state. If a node is currently syncing logs or negotiating states, the probe fails, and the headless load balancer stops routing external client traffic to it.

### Q3: How do you handle a split-brain scenario if a network partition occurs inside a Kubernetes cluster?
*   **The Scenario:** A partition separates worker nodes hosting `master-0` from those hosting `master-1` and `master-2`.
*   **StatefulSet Safety:**
    *   `master-0` can no longer reach its peers. It cannot achieve a majority write quorum.
    *   `master-1` and `master-2` remain connected, form a quorum, elect a new leader, and continue writing.
    *   When K8s detects `master-0`'s node is unresponsive, it may try to schedule a new `master-0` pod on the healthy side.
    *   To prevent both `master-0` instances from writing to disk at the same time (corrupting data), Kubernetes uses **Node Fencing** or **Grace Periods**—it guarantees that the old Pod is completely terminated (fenced) before mounting the PVC to the new rescheduled Pod.

### Q4: Why did we choose `ReadWriteOnce` (RWO) instead of `ReadWriteMany` (RWX)?
*   **ReadWriteOnce (RWO):** Volume can be mounted as read-write by a single node. Excellent for database directories like LevelDB, where multi-process write access causes block index corruption.
*   **ReadWriteMany (RWX):** Volume can be mounted by multiple worker nodes simultaneously (e.g., NFS or Ceph). This is not used because each master replica needs an isolated write workspace.

---

## 6. Interview Checklist: Key Terms to Know

- [ ] **StatefulSet:** Orchestration resource for stateful workloads providing stable names and storage.
- [ ] **Volume Claim Templates:** Automates provisioning of dedicated PVCs per stateful pod index.
- [ ] **Headless Service (`clusterIP: None`):** Bypasses load balancer IPs to return direct Pod A records.
- [ ] **DNS-based Service Discovery:** Dynamically resolving scraper endpoints using DNS A records.
- [ ] **Startup / Liveness / Readiness Probes:** Pod monitoring lifecycles.
- [ ] **RWO vs. RWX Access Modes:** Access boundaries for persistent disks.
