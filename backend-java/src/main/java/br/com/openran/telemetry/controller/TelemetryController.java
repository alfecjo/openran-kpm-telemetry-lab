package br.com.openran.telemetry.controller;

import br.com.openran.telemetry.dto.KpmTelemetryEventDto;
import br.com.openran.telemetry.service.TelemetryIngestionService;
import jakarta.validation.Valid;
import org.springframework.http.HttpStatus;
import org.springframework.http.MediaType;
import org.springframework.http.ResponseEntity;
import org.springframework.web.bind.annotation.*;
import org.springframework.web.servlet.mvc.method.annotation.SseEmitter;

import java.util.List;

@RestController
@RequestMapping("/api/v1/telemetry")
@CrossOrigin(origins = "${app.cors.allowed-origins}")
public class TelemetryController {

    private final TelemetryIngestionService ingestionService;

    public TelemetryController(TelemetryIngestionService ingestionService) {
        this.ingestionService = ingestionService;
    }

    @PostMapping
    public ResponseEntity<Void> ingestTelemetry(@Valid @RequestBody KpmTelemetryEventDto event) {
        boolean created = ingestionService.ingest(event);
        return created
                ? ResponseEntity.status(HttpStatus.ACCEPTED).build()
                : ResponseEntity.status(HttpStatus.OK).build();
    }

    @GetMapping("/ues")
    public List<Long> getActiveUes() {
        return ingestionService.getActiveUeIds();
    }

    @GetMapping
    public List<KpmTelemetryEventDto> getRecentTelemetry(@RequestParam(required = false) Long ueId) {
        return ingestionService.getRecentEvents(ueId);
    }

    @GetMapping(value = "/stream", produces = MediaType.TEXT_EVENT_STREAM_VALUE)
    public SseEmitter streamTelemetry() {
        return ingestionService.registerSseClient();
    }
}
