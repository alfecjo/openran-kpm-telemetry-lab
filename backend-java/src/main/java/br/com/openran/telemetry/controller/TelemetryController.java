package br.com.openran.telemetry.controller;

import org.springframework.http.MediaType;
import org.springframework.http.ResponseEntity;
import org.springframework.web.bind.annotation.*;
import org.springframework.web.servlet.mvc.method.annotation.SseEmitter;

import java.io.IOException;
import java.util.List;
import java.util.concurrent.ConcurrentLinkedDeque;
import java.util.concurrent.CopyOnWriteArrayList;

@RestController
@RequestMapping("/api/v1/telemetry")
@CrossOrigin(origins = "*")
public class TelemetryController {

    private final ConcurrentLinkedDeque<KpmTelemetryEvent> history = new ConcurrentLinkedDeque<>();
    private final CopyOnWriteArrayList<SseEmitter> emitters = new CopyOnWriteArrayList<>();
    private static final int MAX_HISTORY = 100;

    public record KpmTelemetryEvent(
            long timestampMs,
            long ueId,
            double throughputDlKbps,
            double throughputUlKbps,
            long e2LatencyUs,
            double slaThresholdKbps,
            String status,
            String recommendation
    ) {}

    @PostMapping
    public ResponseEntity<Void> ingestTelemetry(@RequestBody KpmTelemetryEvent event) {
        history.addFirst(event);
        while (history.size() > MAX_HISTORY) {
            history.removeLast();
        }

        // Notifica todos os clientes Angular conectados via SSE em tempo real
        for (SseEmitter emitter : emitters) {
            try {
                emitter.send(SseEmitter.event().name("kpm-event").data(event));
            } catch (IOException e) {
                emitters.remove(emitter);
            }
        }

        return ResponseEntity.accepted().build();
    }

    @GetMapping
    public List<KpmTelemetryEvent> getRecentTelemetry() {
        return List.copyOf(history);
    }

    @GetMapping(value = "/stream", produces = MediaType.TEXT_EVENT_STREAM_VALUE)
    public SseEmitter streamTelemetry() {
        SseEmitter emitter = new SseEmitter(0L);
        emitters.add(emitter);
        emitter.onCompletion(() -> emitters.remove(emitter));
        emitter.onTimeout(() -> emitters.remove(emitter));
        return emitter;
    }
}
