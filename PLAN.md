instance comp

- generate meshlet ranges, cull instances

for each instance:

- if not visible skip
- generate meshlet ranges, e.g: 64, 64, 64, 64, 63, where 64 is workgroup size
- output: [(instance_id, first_meshlet_id_in_instance, meshlet_count),...]

meshlet cull comp

- input: each lane needs a single (instance_id, meshlet_id). each workgroup thus needs a range of meshlets to process. [(instance_id, first_meshlet_id_in_instance, meshlet_count),...]

- cull meshlets, generate final meshlet list

meshlet draw (mesh shader only)

- input: [(instance_id, meshlet_id),...]
- draw the visible meshlets

1. DONE setup the data structures, so we can just dispatch the mesh shader first
2. dispatch from the compute shader the visible meshlets instead of cpu generated
3. generate the meshlet ranges for the meshlet cull shader from the instance cull shader
4. cull instances
5. cull meshlets

6.

meshlet draw. needs instance and meshlet id list.

structures

struct MeshletRange {
uint32 instance_id;
uint32 meshlet_base_id_in_instance;
uint32 meshlet_count;
};
