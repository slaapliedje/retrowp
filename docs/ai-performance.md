# AI on the Pi: how fast it is

RetroWP's grammar check, chat, thesaurus and dictation run on the
offload Pi (a Raspberry Pi 5 with 16 GB, the RS-232 HAT, and the AI HAT+ 2
with its Hailo-10H), not on the vintage machine. This page records what
they cost, measured on 2026-11-29, so anyone deciding between the Pi's CPU
and the HAT, or between models, starts from numbers rather than from the
HAT's 40 TOPS.

**The short version:** for these jobs the Pi 5's own CPU is the faster
place to run the model, by about two to one, so it is the default. The HAT
is supported (`LLM=hailo start_print_gw.sh`) and stays an option for
bigger models as Hailo's software improves. Seen from the Atari, a grammar
check or a chat reply takes about 2 seconds once the model is loaded; the
serial line adds well under a second.

## The language model: Hailo-10H against the Pi's CPU

The same model, qwen2.5 1.5B instruct, served by hailo-ollama (Hailo's
model zoo GenAI v5.1.1) on the HAT and by Ollama 0.40 on the CPU, timed
through the gateway's own request handler (`host/tools/llm_bench.py`), so
the prompt and the parsing are exactly what a vintage machine's request
gets. Median of three runs after a warm-up.

| Job | Hailo-10H | Pi 5 CPU |
|---|---|---|
| Grammar check of a 15-word paragraph with three planted errors | 3.0 s, 2 of 3 found | 1.6 s, 2 to 3 of 3 found |
| Chat: "In one sentence, what is a word processor?" | 3.3 s | 1.6 s |
| Thesaurus: "happy" | 3.9 s | 2.0 s |

The HAT's bigger model, llama3.2 3B, found all three grammar errors but
took 137 s for the grammar check and over 240 s for the chat prompt, past
the 90 s an Atari waits. Small models are fast but not obedient: no 1.5B
model kept to the "quote :: problem :: fix" answer format, so the gateway
asks instead for the corrected paragraph and finds the changed words
itself (`--llm-grammar-style rewrite`).

To reproduce on the Pi:

    llm_bench.py --url http://127.0.0.1:11434 --model qwen2.5:1.5b --grammar-style rewrite
    llm_bench.py --url http://127.0.0.1:8000 --model qwen2.5-instruct:1.5b --grammar-style rewrite

## Dictation

whisper.cpp on the Pi 5's CPU, transcribing an 11-second recording
(whisper.cpp's own `jfk.wav`), model load included:

| Model | Time |
|---|---|
| tiny.en | 2.0 s |
| base.en | 2.6 s |
| small.en | 12.5 s |

base.en is the default: faster than real time by four to one, and
accurate on clear speech. Hailo publishes a Whisper-Base compiled for the
10H, run through HailoRT rather than hailo-ollama; it has not been tried
(milestone T25.4), and given the result above it would have to beat
2.6 s to be worth it.

## End to end, from a real TT030

Tools > Grammar Check and Tools > Chat on a TT030 (the MiSTer core, TOS
5), over RS-232 at 9600 baud raised to 19200 by the link's own speed
negotiation, with the Pi's CPU serving the model. Times are from the
serial relay's log.

| Step | Time |
|---|---|
| Handshake and speed change | 0.35 s |
| Grammar check, model not yet loaded | 6.2 s |
| Chat, model loaded | 1.8 s |

All three planted errors were found and applied ("The team are excited to
announce there new product, which dont require any special setup" became
"The team is excited to announce their new product, which does not
require any special setup"). The difference between the two requests is
the model's load: Ollama unloads a model after five idle minutes, and the
next request waits about four seconds for it.

## What a Pi 5 is good for here

- Grammar, chat and thesaurus with a 1.5B model: about 2 s a request.
- Dictation with Whisper base: faster than real time.
- A 3B model is too slow for an interactive request on either the CPU or
  the HAT today.
