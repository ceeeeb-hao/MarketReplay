# Case ID · Ask one question

- **Class** Historical H or synthetic S. Keep unverified candidates outside the catalog.
- **Component and contract** Name the hook, protocol or observer. State the unit, clock and observation boundary.
- **Provenance** Link the original report, direct parent and fix by full commit IDs. For synthetic cases identify the model version, fixture and seed if applicable.
- **Rights** Record attribution, license at the pinned revision and redistribution review for every included artifact. Exclude private data and third-party binaries.
- **Input** List the smallest steps. Distinguish constructed fixtures from captured messages.
- **Prediction** State exactly which event, field, direction and values would distinguish the two runs. Name an observation that would refute the claim.
- **Control** Provide a nearby input that should produce the same outcome on both versions.
- **Impact** Identify the earliest observable consequence. Label predictions separately from observed decisions.
- **Limit** Give at least one conclusion the data cannot support.
- **Reproduction** List tools, time and storage costs, trusted inputs and new output directory. Separate archived observations from a fresh execution.
- **Evidence** Include normalized outputs, hashes, repeat count, known gaps and redaction review.

## Before registration

1. Validate the claim and its control independently. An issue or a closed PR alone is insufficient.
2. Add reviewed data and tests. For a historical case, register its pinned revisions and runner explicitly. Keep commands out of the catalog.
3. Test tampering, mismatched revisions, missing prerequisites and a normal control. Confirm offline verification from an empty directory. Check both language guides.
4. Update the fixed registry in the same review as the CLI checks. A catalog edit alone cannot register a new runner.
