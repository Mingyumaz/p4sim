# Running simulations in parallel

P4sim follows the simulator your program selects. Parallel simulation is
optional. Building with parallel support leaves runs with ns-3's default
simulator unchanged.

## When it pays

Try parallel simulation if several parts of a large network carry traffic
at the same time. Start with one thread per physical core. Check the delays
on the links between partitions first. The shortest such delay limits how
far a partition can advance before synchronizing with its neighbours
(the lookahead). Short delays mean more waiting.

In the [fat-tree measurements](performance.md#parallel-runs) on eight cores,
eight Unison threads gave a 6.80× speed-up over the default simulator for
the traffic phase of the mixed tree at k=8 and 1 µs. The smaller tree
(k=4) gave 3.94×. At k=8 with 10 ns links the gain fell to 4.10×.
Going from eight to sixteen threads slowed both trees at 1 µs.
Keep the delays your network requires.

## Unison or MPI

Unison runs one process on one machine, with one copy of the network in
memory; it needs Unison for ns-3 in place of an ns-3 release. MPI runs
several processes, on one machine or several, with an ns-3 release; every
process (rank) builds the whole network.

| Choice | Unison | MPI |
|---|---|---|
| Execution | Several threads in one process | Several processes (ranks) on one or more machines |
| Build | Unison for ns-3 with `--enable-mtp` | ns-3 with `--enable-mpi` |
| Helper | `P4MtpHelper` | `P4MpiHelper` |
| Links the helper can split | P4 and ns-3 point-to-point links, also switched Ethernet with `P2P_AND_ETHERNET_LINKS` | P4 point-to-point links only |
| Example | [p4-multithread](../examples/p4-multithread.cc) | [p4-mpi](../examples/p4-mpi.cc) |
| Expected result in the example | Same packets at the same simulated times as with the default simulator | Same packets at the same simulated times as with one rank |

Both examples run a line of switches with hosts attached, without
congestion. Compare the
received packet count and the sum of arrival times in nanoseconds.
The [Unison tests](../test/p4-mtp-helper-test-suite.cc) compare counts and
time sums per host. The [MPI tests](../test/p4-mpi-test-suite.cc) compare
runs with different numbers of ranks.

## Same results as the default simulator?

On a network without congestion, a parallel run gives the same packets at
the same simulated times as the default simulator, with any number of
threads or ranks. The examples and the tests above check this.

Under congestion, two events can fall in the same nanosecond, for example
two frames that reach a switch's queue together. The default simulator
runs such events in the order in which they were scheduled. In a parallel
run, an event from another system or rank enters the event queue through
a mailbox or an MPI message, so its place among the events of that
nanosecond can differ. Which frame is queued first decides which one
waits or, in a full queue, is dropped, so arrival times and in principle
drops can differ:

- With Unison the order depends on the partition, not on the threads. In
  our runs, the same partition gave the same results every time and with
  any number of threads, but they could differ from those of the default
  simulator.
- With MPI the order depends on when the messages of the other ranks
  arrive, so two runs of the same command can give different results.

In fat trees with `p4-benchmark` (P4sim 2.4.0), a k=8 tree at 50 % load
gave the same results with 8 and 16 Unison threads in every run; the sum
of the arrival times of its 19,200 packets was 4,266 ns above that of the
default simulator. A k=4 tree at 90 % load in four MPI ranks gave one of
two results in ten runs, 19 ns apart. At 10 % load every run matched the
default simulator. Compare exact values only on networks without
congestion; on congested ones, compare statistics.

## Run a network in several threads

Follow the [Unison build instructions](installation.md#several-threads-unison-for-ns-3).
From the root of that tree, run the example twice.

```bash
./ns3 run "p4-multithread --threads=0"
./ns3 run "p4-multithread --threads=4"
```

The first run uses the default simulator. In the second, look for the
requested thread count and the number of systems. A system groups nodes
that Unison simulates together. With only one system there is no work
to divide among threads.

In your program, include `ns3/p4-mtp-helper.h`. Enable Unison before
creating nodes or scheduling events. Use the P4sim helper so the
partition takes all switch ports into account.

```cpp
P4MtpHelper::Enable(4);
// Build the network, install applications and set the stop time.
P4MtpHelper::Partition();
Simulator::Run();
Simulator::Destroy();
```

Call `Partition()` once, immediately before `Run()`. It runs the events
at time zero and returns the number of systems. To inspect the assignment
without applying it, use `P4MtpHelper::GetSystems()`.

If your switches use switched Ethernet between them, try the example
with `--threads=4 --ethernet`. It uses
`P4MtpHelper::Partition(MicroSeconds(10), P4MtpHelper::P2P_AND_ETHERNET_LINKS)`
to split the 10 µs links between switches while keeping each host on a
1 µs link with its switch.

## Run a network in several processes

Follow the [MPI build instructions](installation.md#several-processes-mpi).
From the ns-3 root, compare one rank with two.

```bash
./ns3 run p4-mpi --command-template="mpiexec -n 1 %s --partition"
./ns3 run p4-mpi --command-template="mpiexec -n 2 %s --partition"
```

Rank 0 prints `switches per rank` and the totals across ranks. Check that
both ranks have switches. Without `--partition`, this example assigns
switches in turn to the ranks.

In your program, include `ns3/mpi-interface.h` and `ns3/p4-mpi-helper.h`.
Run the following steps on every rank.

1. Select `ns3::DistributedSimulatorImpl` and call
   `MpiInterface::Enable(&argc, &argv)` before creating nodes.
2. Build the same complete topology on every rank, then call
   `P4MpiHelper::Partition()` after installing the links and before
   installing applications. It returns the number of groups. If there
   are fewer groups than ranks, the highest ranks have no nodes.
3. Set up flow tables, applications and traces only for nodes for which
   `P4MpiHelper::IsLocal(node)` returns true.
4. Call `Simulator::Run()` and `Simulator::Destroy()`. As in the example,
   use `MPI_Reduce` to sum local counts on rank 0 before calling
   `MpiInterface::Disable()`.

See the [simulator setup code](switch.md#parallel-simulators) for the
binding and how to assign ranks by hand.

## Rules and limits

- Both helpers keep the ends of a CSMA link together and split eligible
  links only if their delay is positive and at least `minLookahead`.
- Once Unison splits a switched-Ethernet link, leave both devices attached
  and keep `Delay`, `DataRate` and `Framing` fixed.
- Under Unison, Thrift time queries use the switch's last clock sample
  because the server thread has no simulation clock.
- `P4Controller` callbacks from different systems can run concurrently,
  so protect shared state.
- Under Unison, when an event in system A changes a switch in system B
  through the runtime API, `SimulationNow()` returns the switch's last
  clock sample in B. Its queues and newly loaded direct meters use
  that time too (meters require the
  [clock patch](../patches/bmv2-meter-clock.patch)).
  A `set_node_rate` command updates the PIFO bucket but leaves B's
  dequeue events in place. A higher rate may take effect on the wire
  only at the next scheduled dequeue.
- Avoid changing another system's switch through its ns-3 API, such as
  `P4PifoTreeScheduler::SetRate()`, since the runtime safeguards do not
  cover these calls.
- With MPI, a remote switch has no local P4 core (`GetCore()` returns
  null), and `P4Controller` can reach only local switches.
- A serialized packet crossing ranks must fit in a 2000-byte ns-3 MPI
  message including its 16-byte header (24 bytes with the null message
  simulator), or the sending rank stops the simulation.
- `P4MpiHelper::Partition()` balances switch counts without measuring
  traffic, so consider assigning ranks by hand if a few switches are busy.
- P4sim does not support Unison's hybrid simulator (`--enable-mtp` with
  `--enable-mpi`).

See [Parallel simulators](switch.md#parallel-simulators) for link setup,
clock sampling and when the switch processes deferred runtime changes.

## Measure it

Use the [p4-benchmark commands](performance.md#reproduce-the-runs) for
your build. Compare `run_s` in the `RESULT` line against the same network
in the same build with `--threads=0` and no `--mpi`. Without congestion,
`received`, `frames` and `arrival_ns` agree; with it they can differ
slightly ([Same results](#same-results-as-the-default-simulator)). For
short runs, include setup time too.
In Unison runs, compare `threads` (requested) with `systems` (the number of
systems in the partition). Unison uses the smaller of the two counts.
The [parallel results](performance.md#parallel-runs) cover one machine,
including the MPI runs.
