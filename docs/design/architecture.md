# Architecture diagrams

What the code does today, drawn from the source. The planned design, including parts that don't exist yet, is in [`uml_diagrams/`](../../uml_diagrams).

- [Modules](#modules)
- [The life of a run](#the-life-of-a-run)
- [The event loop](#the-event-loop)
- [Why latency matters](#why-latency-matters)

## Modules

An arrow means "depends on", as declared in each module's `CMakeLists.txt`. Dashed boxes have a CMake target but no code yet; so do `concurrency` and `experiments`, which nothing uses so far.

```mermaid
flowchart TD
    web["<b>web</b><br/>React client"]
    api["<b>api</b><br/>HTTP server, JSON,<br/>job registry"]
    gateway["<b>gateway</b><br/>run_simulation,<br/>event loop"]
    sim["<b>sim</b><br/>agents, event queue,<br/>V(t), RNG, fake book"]
    analytics["<b>analytics</b><br/>candles, markout,<br/>market quality"]
    bench["<b>bench</b><br/>clock, histogram,<br/>tape replay"]
    tools["<b>tools</b><br/>flowgen"]
    feed["<b>feed</b><br/>market data encoding"]
    engine["<b>engine</b><br/>matching core (#50)"]

    web -. "HTTP / JSON" .-> api
    tools --> api
    api --> gateway
    gateway --> sim
    gateway --> analytics
    gateway --> bench
    gateway --> engine
    analytics --> feed
    analytics --> engine
    bench --> sim
    sim --> engine
    feed --> engine

    classDef web fill:#f8dcd9,stroke:#b85450,color:#1a1a1a
    classDef api fill:#ffe6cc,stroke:#d79b00,color:#1a1a1a
    classDef sim fill:#dff0d8,stroke:#82b366,color:#1a1a1a
    classDef data fill:#dae8fc,stroke:#6c8ebf,color:#1a1a1a
    classDef bench fill:#eeeeee,stroke:#888888,color:#1a1a1a
    classDef empty fill:#ffffff,stroke:#9673a6,stroke-dasharray:5 4,color:#1a1a1a
    class web web
    class api,gateway,tools api
    class sim sim
    class analytics data
    class bench bench
    class feed,engine empty
```

`web` and `api` also share one file, [`api/schema.json`](../../api/schema.json): the server embeds it at build time and the mock backend in `web` imports it.

`flowgen` runs a simulation and records every command that reaches the book; `bench-replay` (in `bench`) replays the recording without agents.

Until the engine exists, orders match in `sim::FakeBook`, a simple price-time book inside `sim`.

## The life of a run

One worker thread runs simulations one at a time. HTTP threads only read what it has produced so far, so polling never waits for a simulation step longer than one append.

```mermaid
sequenceDiagram
    actor User
    participant Web as Web client
    participant API as API (HTTP threads)
    participant Worker as Worker thread
    participant Sim as MarketSimulation

    Web->>API: GET /api/schema
    API-->>Web: parameters, ranges, defaults
    Note over Web: builds the form

    User->>Web: Run
    Web->>API: POST /api/simulations (config)
    alt invalid config
        API-->>Web: 400 with the field and the reason
        Web-->>User: marks that field
    else valid config
        API->>Worker: job added to the queue
        API-->>Web: 202 with run_id
        par simulation
            opt burn-in configured
                Worker->>Sim: burn_in_step() until it is over
                Note over Sim: agents trade, nothing is kept
            end
            loop every bucket (100 ms of sim time by default)
                Worker->>Sim: next_bucket()
                Sim-->>Worker: candle, mid, V(t), spread, depth
                Note over Worker: appended to the job, under its lock
            end
            Worker->>Sim: summary()
            Sim-->>Worker: market quality, agent stats, latency
        and polling
            loop every 500 ms
                Web->>API: GET /api/simulations/{id}
                API-->>Web: status and progress
                opt 1.5 s since the last
                    Web->>API: GET .../result?from=n
                    API-->>Web: only the buckets from n on
                    Web-->>User: the chart grows
                end
            end
        end
        Web->>API: GET .../result?from=n
        API-->>Web: last buckets and the summary
        Web-->>User: final chart and metrics
    end
```

Cancel sends `DELETE /api/simulations/{id}`. The worker checks for it before each event, stops, and drops the partial result.

## The event loop

`MarketSimulation` has one queue of events in virtual time. Nothing runs in parallel: latency is only the difference between when a message is sent and the time it is queued for.

```mermaid
flowchart TD
    queue[("<b>Event queue</b><br/>ordered by time,<br/>then by insertion")]
    pop["Take the earliest event<br/>move V(t) up to its time"]
    kind{"Event type"}
    think["<b>Agent decides</b><br/>sees only what<br/>has reached it"]
    note[("<b>Agent's inbox</b><br/>changes its inventory,<br/>open orders, trade flow")]
    exec["<b>Book executes it</b><br/>and the time it takes<br/>is measured"]
    metrics["<b>Metrics</b><br/>trades, top of book,<br/>fills, P&L"]
    close["<b>Bucket closed</b><br/>and handed to the API"]

    queue --> pop --> kind
    kind -- "timer, signal,<br/>book update" --> think
    note -- "read just before<br/>it next decides" --> think
    kind -- "command arrives" --> exec
    think -- "commands<br/><b>+ order latency</b>" --> queue
    think -- "next timer" --> queue
    exec -- "book update<br/><b>+ feed latency</b>" --> queue
    exec -- "trades, own fills<br/><b>+ feed latency</b>" --> note
    exec --> metrics
    metrics -- "at each bucket end" --> close

    classDef time fill:#fff2cc,stroke:#d6b656,color:#1a1a1a
    classDef agent fill:#dff0d8,stroke:#82b366,color:#1a1a1a
    classDef book fill:#e8dff5,stroke:#9673a6,color:#1a1a1a
    classDef data fill:#dae8fc,stroke:#6c8ebf,color:#1a1a1a
    class queue,pop,kind time
    class think,note agent
    class exec book
    class metrics,close data
```

Trades and fills only change what an agent knows, so they don't go through the queue. They wait in the agent's inbox, and it reads those that have arrived just before the next thing it acts on: the same order, without the cost of the queue.

During the burn-in the loop is the same. When it ends, every metric starts again from zero, while the book, the agents and V(t) go on as they are.

Who hears what:

| Agent | Acts on | Sees |
|---|---|---|
| Noise trader | its own random timer | the book as it was one feed latency ago |
| Market maker | a timer (`refresh_ms`) and book updates | every change at the top of the book |
| Informed trader | a signal every `signal_delay_ms` and book updates | V(t) as it was `signal_delay_ms` ago, plus noise, and every change at the top of the book |
| Momentum trader | a timer (`lookback_ms`) | every trade |

- Each message draws its own latency from the agent's distribution, but messages between one agent and the book never overtake each other: a cancel can't arrive before its order.
- Every agent has one random stream for decisions and one for latencies, so the same seed and config always give the same run.

## Why latency matters

Adverse selection is not coded anywhere. It comes out of the order in which messages arrive. Here the true value rises and an informed trader reaches a market maker's old quote before the market maker can move it (times are the default medians).

```mermaid
sequenceDiagram
    participant I as Informed trader
    participant B as Book
    participant M as Market maker

    Note over B,M: the ask rests at 10,002
    Note over I: signal: V(t) is now 10,008
    I->>B: IOC buy at 10,002 (order latency 30 us)
    Note over B: trade at 10,002, the ask is gone
    B-->>I: fill (feed latency 50 us)
    B-->>M: fill and book update (feed latency 20 us)
    Note over M: sold too low, moves its quotes up<br/>now or at its next timer
    M->>B: cancel and new quotes (order latency 15 us)
```

The market maker sold at 10,002 something worth 10,008. The mid follows V(t) up, so the 1 s markout of that fill is negative for the market maker and positive for the informed trader.
