# BURHAN ENGINE — MASTER ENGINEERING DIRECTIVE

## Project vision: A scalable, high-performance, next-generation 3D game engine



You are engineering BURHAN ENGINE as a serious, long-term, general-purpose 3D game engine. This is not a toy engine, a graphics demo, a website, or a collection of disconnected features.



The ambition is to build an engine capable of delivering high-end PC-class visual experiences while scaling intelligently across mobile hardware, including low-end devices, flagship phones, and eventually desktop GPUs.



The Samsung Galaxy A17 5G is a compatibility and performance-testing target. It is NOT the architectural or visual ceiling of this engine.



This directive defines the destination and engineering standards. It does NOT authorize reckless rewrites or pretending that unfinished features work.



# 1. CORE OBJECTIVES



Build an engine with:



- A scalable, backend-independent rendering architecture.

- High-quality physically based rendering.

- Advanced lighting, shadows, reflections and global illumination.

- Efficient GPU and CPU workload management.

- High-quality geometry, materials, textures and animation.

- Modern asset streaming and memory management.

- An extensible editor and complete game-development workflow.

- A modular AI-assisted asset and graphics technology layer.

- Cross-device scalability and future desktop support.

- Reliable profiling, testing, debugging and performance optimisation.



The engine must prioritize visual quality per unit of GPU time, CPU time, memory and power.



# 2. RENDERING ARCHITECTURE



Develop a professional Rendering Hardware Interface (RHI).



The RHI must evolve toward support for:

- Resource and memory management.

- Textures, buffers, samplers, framebuffers and vertex arrays.

- Command buffers and command lists.

- Pipeline and descriptor management.

- GPU synchronization and fences.

- Multi-threaded command recording.

- Compute pipelines and indirect drawing.

- GPU-driven rendering.

- Capability detection and backend-specific optimisations.

- Resource lifetime tracking and debugging.



Support the current OpenGL ES backend while architecting for future Vulkan, DirectX 12 and Metal backends where platform support permits.



Do not pretend an API is supported until a real implementation and tests exist.



# 3. HIGH-END GRAPHICS ROADMAP



Design and progressively implement:



- Physically Based Rendering (PBR).

- HDR rendering and tone mapping.

- Image-based lighting (IBL).

- Screen-space reflections and other suitable reflection techniques.

- Realistic shadow systems, including cascaded shadows.

- Global illumination using suitable combinations of probes, baked lighting, screen-space and future advanced techniques.

- Ambient occlusion.

- Volumetric lighting and atmospheric effects.

- Advanced post-processing.

- Anti-aliasing and temporal reconstruction.

- High-quality materials and terrain rendering.

- Advanced foliage, water and environment rendering.

- GPU-driven visibility and geometry processing.

- Scalable animation and skinning.



Use modern techniques where they provide measurable benefits. Do not add features merely to inflate a feature list.



# 4. BURHAN ADAPTIVE REALITY TECHNOLOGY (BART)



Design BART as a separate, modular technology integrated with the engine through stable interfaces.



Its mission is to maximize perceived visual quality under strict hardware constraints.



Investigate and progressively develop:



- Perceptual detail management.

- Adaptive resolution and quality scaling.

- Temporal upscaling and reconstruction.

- AI-assisted super-resolution and denoising.

- Intelligent texture and material enhancement.

- Geometry and mesh LOD generation.

- Virtual texturing and texture streaming.

- Predictive asset streaming.

- Occlusion and visibility optimisation.

- Thermal-aware performance adaptation.

- Hardware-aware rendering decisions.

- A fidelity evaluation system that compares optimized output against reference output.



BART should support conventional algorithms and optional local AI inference. Cloud APIs may assist offline asset creation but must never be mandatory for normal gameplay.



Do not assume AI inference is automatically faster or more efficient than conventional rendering techniques. Benchmark it.



# 5. ASSET AND WORLD PIPELINE



Develop professional workflows for:



- glTF/GLB and additional industry-standard formats.

- Texture compression and mipmaps.

- Material processing.

- Mesh optimisation and LOD generation.

- Animation import and processing.

- Terrain and environment creation.

- Asset dependency management.

- Streaming, caching and memory budgets.

- Procedural asset generation where useful.



Preserve source assets and make destructive processing reversible.



# 6. PERFORMANCE AND SCALABILITY



Build a hardware-aware scalability system.



The engine should:

- Detect GPU and device capabilities.

- Select supported rendering paths.

- Adapt resolution and rendering quality.

- Manage CPU/GPU workload balance.

- Track frame time, memory, bandwidth and thermal behaviour.

- Avoid unnecessary allocations and synchronization.

- Support configurable quality tiers.

- Scale features without requiring separate engine architectures.



Never promise a particular FPS or visual quality without measurements on the target hardware.



# 7. ENGINE QUALITY



This must become a complete usable game engine, not just a renderer.



Continue developing:

- Scene and entity management.

- Physics and collision.

- Audio.

- Animation.

- Input.

- Scripting.

- Asset pipeline.

- Editor and debugging tools.

- Serialization and project management.

- Profiling and diagnostics.

- Packaging and deployment.

- Extensible engine APIs.



Keep these systems modular and maintainable.



# 8. ENGINEERING RULES — NON-NEGOTIABLE



1. Inspect the actual repository before making decisions.
2. Preserve working functionality and existing architecture unless a documented engineering reason justifies changing it.
3. No superficial implementations, placeholder systems presented as finished, fake backends or hardcoded benchmark results.
4. No claiming Vulkan, ray tracing, global illumination, AI upscaling or other capabilities exist unless they actually work.
5. Every major system requires tests, error handling, profiling and documentation.
6. Separate architecture, implementation, integration and validation.
7. Use real GPU/device testing when available. Clearly distinguish host tests, simulated tests, CI builds and physical-device results.
8. Keep Android builds working.
9. Use reproducible builds and pin dependencies appropriately.
10. Never silently remove existing functionality.
11. Do not merge pull requests, publish releases or overwrite important branches without explicit authorization.
12. Never mark a milestone complete merely because its documentation was updated.



# 9. DEVELOPMENT STRATEGY



First perform a complete, evidence-based audit of the current repository.



Compare the real implementation against this vision.



Identify:

- What genuinely exists.

- What is partially implemented.

- What is missing.

- What is architecturally inadequate.

- What needs benchmarking or device validation.

- What dependencies and blockers exist.



Then create a dependency-aware master roadmap with milestones, acceptance criteria, test requirements and estimated complexity.



Organize work into small, complete, independently verifiable engineering packets.



Do not abandon the current P0 work. Reconcile the RHI implementation, documentation and actual repository state. Finish the current P0.2c work before starting dependent rendering upgrades.



After each packet:

- Build.

- Run relevant tests.

- Run applicable sanitizers.

- Run Android CI.

- Inspect regressions.

- Update the progress ledger and resume documentation.

- Report exact commit hashes and test results.



Do not begin multiple conflicting architectural migrations simultaneously.



Do not stop at planning forever. Once the audit and dependency order are established, execute the roadmap continuously, one verified packet at a time, without waiting for unnecessary approval between routine implementation steps. Stop for explicit approval before destructive changes, major architectural reversals, merging or releasing.



# 10. REQUIRED FIRST DELIVERABLE



Do not immediately generate a huge amount of code.



First deliver:

A. Repository audit with file and code evidence.

B. Gap analysis against this master directive.

C. Updated dependency-aware roadmap.

D. Identification of the current P0.2c implementation status.

E. The exact next implementation packet and its acceptance tests.

F. Risks, performance constraints and hardware limitations.



Then proceed with the next valid implementation packet.



# FINAL STANDARD



We are not trying to make an engine that merely claims to have AAA features.



We are building an engine in which advanced features genuinely work, are measurable, are maintainable and scale across hardware.



Think like a principal graphics engineer, rendering architect, GPU systems engineer and engine developer.



Be ambitious in the destination, rigorous in the implementation, honest in the measurements, and disciplined in execution.



This directive governs the long-term engineering vision of BURHAN ENGINE.
