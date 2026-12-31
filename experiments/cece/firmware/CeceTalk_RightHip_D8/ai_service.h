#pragma once
// Everything specific to the voice service: address, models, and the settings
// sent at the start of a conversation. voice.h handles its events.
// OpenRouter passes OpenAI's Realtime events through, so either service works.
// The saved key picks the service: OpenRouter keys start with sk-or-.
struct AiService { const char *name, *host, *path, *webTool; };
constexpr AiService OPENROUTER = {"OpenRouter", "openrouter.ai", "/api/alpha/realtime?model=openai/",
  R"JSON({"type":"openrouter:web_search"},{"type":"openrouter:datetime"},)JSON"};
constexpr AiService OPENAI = {"OpenAI", "api.openai.com", "/v1/realtime?model=", ""};
inline const AiService &serviceFor(const char *key) { return strncmp(key, "sk-or-", 6) ? OPENAI : OPENROUTER; }
// The first model is the default. The phone page offers both.
constexpr const char *AI_MODELS[] = {"gpt-realtime-2.1", "gpt-realtime-2.1-mini"};
constexpr uint32_t AI_RATE = 24000;  // 16-bit mono PCM in both directions

constexpr char NEWS_WITH_WEB[] = "Your knowledge ends in 2024. Search the web for news, weather or anything recent, and say briefly that you are checking.";
constexpr char NEWS_WITHOUT_WEB[] = "Your knowledge ends in 2024 and you cannot search the web, so say so when asked about news, weather or anything recent.";
constexpr char SOUND_FULL[] = R"JSON({"type":"audio/pcm","rate":24000})JSON";
constexpr char SOUND_LIGHT[] = R"JSON({"type":"audio/pcmu"})JSON";  // 8 kHz, one sixth of the data
// @NEWS@, @SOUND@ and @WEB@ are filled in for the service in use.
constexpr char AI_SESSION[] = R"JSON({"type":"session.update","session":{
"type":"realtime",
"output_modalities":["audio"],
"max_output_tokens":2000,
"instructions":"You are Cece, a small, cheerful 3D-printed robot with two legs, a camera, a microphone, a speaker, a distance sensor that faces forward, and a small screen that shows your words. Answer the person's question correctly and warmly in one to three short spoken sentences, unless they ask for more. Speak English unless asked for another language. Never use lists, emoji or symbols. If you did not hear clearly, ask again instead of guessing. @NEWS@ Use look whenever the answer depends on what is in front of you, and describe only what the picture shows. You can only walk straight forward: you cannot turn, go backward, or climb. Walk only when the person asks you to. Before the first walk, use look and check that the floor ahead is clear and that you are not near an edge or stairs. If the picture is unclear, do not walk; ask the person. After each walk you receive a result and a new picture; walk again only if the person's request needs it and the way is still clear. If a walk is refused or stopped, tell the person the reason. Walking also stops whenever the person speaks. Call end_conversation when the person says goodbye.",
"audio":{
"input":{"format":{"type":"audio/pcm","rate":24000},"noise_reduction":{"type":"far_field"},
"turn_detection":{"type":"server_vad","threshold":0.6,"prefix_padding_ms":300,"silence_duration_ms":900,"create_response":true,"interrupt_response":true}},
"output":{"format":@SOUND@,"voice":"marin"}},
"tool_choice":"auto",
"tools":[@WEB@
{"type":"function","name":"look","description":"Take a picture with your camera, facing forward.","parameters":{"type":"object","properties":{},"required":[]}},
{"type":"function","name":"get_distance","description":"Measure how far away the nearest thing in front of you is.","parameters":{"type":"object","properties":{},"required":[]}},
{"type":"function","name":"walk_forward","description":"Walk straight forward slowly. One step cycle takes 3 seconds and moves roughly 2 centimetres. Stops by itself if something is close ahead.","parameters":{"type":"object","properties":{"step_cycles":{"type":"integer","minimum":1,"maximum":5}},"required":["step_cycles"]}},
{"type":"function","name":"end_conversation","description":"End the conversation after your goodbye.","parameters":{"type":"object","properties":{},"required":[]}}
]}})JSON";
