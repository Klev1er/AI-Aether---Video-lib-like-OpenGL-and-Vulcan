package com.aether.gfx;

import java.util.*;

/**
 * Declarative RenderGraph for Java 17.
 * Automatically synthesizes Read-After-Write (RAW) synchronization barriers
 * and calculates transient resource lifetimes for aggressive VRAM aliasing.
 */
public final class RenderGraph {
    public record PassNode(String name, String stage, List<String> reads, List<String> writes, Runnable executor) {}
    public record SyncBarrier(String resource, String fromPass, String toPass, boolean splitAsync) {}
    public record CompiledPlan(List<PassNode> order, List<SyncBarrier> barriers, Map<String, int[]> transientLifetimes) {}

    private final List<PassNode> passes = new ArrayList<>();
    private final Set<String> transientResources = new HashSet<>();

    public RenderGraph registerTransient(String resourceName) {
        transientResources.add(resourceName);
        return this;
    }

    public RenderGraph addPass(String name, String stage, List<String> reads, List<String> writes, Runnable executor) {
        passes.add(new PassNode(name, stage, List.copyOf(reads), List.copyOf(writes), executor));
        return this;
    }

    public CompiledPlan compile(GpuRuleSet rules) {
        Map<String, String> lastWriter = new HashMap<>();
        List<SyncBarrier> barriers = new ArrayList<>();
        Map<String, int[]> lifetimes = new LinkedHashMap<>();
        boolean splitAsync = rules.barrierPolicy() instanceof GpuRuleSet.AutoSplitAsync;

        for (int i = 0; i < passes.size(); i++) {
            PassNode p = passes.get(i);
            for (String r : p.reads()) {
                if (lastWriter.containsKey(r)) {
                    barriers.add(new SyncBarrier(r, lastWriter.get(r), p.name(), splitAsync));
                }
                if (transientResources.contains(r)) {
                    lifetimes.computeIfAbsent(r, k -> new int[]{i, i})[1] = i;
                }
            }
            for (String w : p.writes()) {
                lastWriter.put(w, p.name());
                if (transientResources.contains(w)) {
                    int[] span = lifetimes.computeIfAbsent(w, k -> new int[]{i, i});
                    span[0] = Math.min(span[0], i);
                    span[1] = Math.max(span[1], i);
                }
            }
        }
        return new CompiledPlan(List.copyOf(passes), List.copyOf(barriers), Collections.unmodifiableMap(lifetimes));
    }

    public void execute(CompiledPlan plan) {
        for (PassNode p : plan.order()) {
            p.executor().run();
        }
    }
}
