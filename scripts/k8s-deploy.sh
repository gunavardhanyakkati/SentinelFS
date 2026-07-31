#!/usr/bin/env bash
# SentinelFS Milestone 5 Kubernetes Deployment & Verification Helper
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"

echo "========================================="
echo "=== SentinelFS Kubernetes Deployment ==="
echo "========================================="
echo ""
echo "Step 1: Docker Image Build"
echo "--------------------------"
echo "Before deploying the manifests, build and tag the SentinelFS container image:"
echo "  docker build -f deploy/docker/Dockerfile.layer1 -t sentinelfs:latest ."
echo ""
echo "If using Minikube, load the image directly into Minikube's local registry:"
echo "  minikube image load sentinelfs:latest"
echo "Or if using Kind:"
echo "  kind load docker-image sentinelfs:latest"
echo ""

echo "Step 2: Dry-run Manifest validation"
echo "-----------------------------------"
for file in master-statefulset.yaml chunk-statefulset.yaml prometheus.yaml grafana.yaml; do
    manifest="${ROOT}/deploy/kubernetes/${file}"
    if [ -f "$manifest" ]; then
        echo "[test] Validating $file syntax..."
        # If kubectl is installed, check syntax using dry-run
        if command -v kubectl &> /dev/null; then
            kubectl apply --dry-run=client -f "$manifest" > /dev/null
            echo "  [PASS] $file matches schema."
        else
            echo "  [INFO] kubectl not found. Skipping schema dry-run check."
        fi
    else
        echo "  [FAIL] Manifest not found: $file"
        exit 1
    fi
done

echo ""
echo "Step 3: Deploy to Kubernetes Cluster"
echo "------------------------------------"
echo "To deploy the topology, run:"
echo "  kubectl apply -f deploy/kubernetes/master-statefulset.yaml"
echo "  kubectl apply -f deploy/kubernetes/chunk-statefulset.yaml"
echo "  kubectl apply -f deploy/kubernetes/prometheus.yaml"
echo "  kubectl apply -f deploy/kubernetes/grafana.yaml"
echo ""

echo "Step 4: Verification & Port Forwarding"
echo "--------------------------------------"
echo "Wait for the pods to transition to Running:"
echo "  kubectl get pods -w"
echo ""
echo "Check PV/PVC dynamic provisioning status:"
echo "  kubectl get pvc"
echo ""
echo "Expose endpoints locally for testing:"
echo "  # Storage RPC gateway"
echo "  kubectl port-forward service/master-service 50051:50051 &"
echo ""
echo "  # Prometheus UI & scraping endpoints"
echo "  kubectl port-forward service/prometheus-service 30090:9090 &"
echo ""
echo "  # Grafana Dashboard UI"
echo "  kubectl port-forward service/grafana-service 30300:3000 &"
echo ""
echo "Open your browser to: http://localhost:30300"
echo "Default Grafana Credentials: admin / admin"
echo "Dashboard folder: SentinelFS -> 'SentinelFS Storage Monitoring'"
echo ""
echo "========================================="
