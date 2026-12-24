package br.com.openran.telemetry.controller;

import br.com.openran.telemetry.dto.RicControlActionDto;
import br.com.openran.telemetry.service.RicControlActionService;
import jakarta.validation.Valid;
import org.springframework.http.HttpStatus;
import org.springframework.http.MediaType;
import org.springframework.http.ResponseEntity;
import org.springframework.web.bind.annotation.*;
import org.springframework.web.servlet.mvc.method.annotation.SseEmitter;

import java.util.List;

@RestController
@RequestMapping("/api/v1/control-actions")
@CrossOrigin(origins = "${app.cors.allowed-origins}")
public class RicControlActionController {

    private final RicControlActionService controlActionService;

    public RicControlActionController(RicControlActionService controlActionService) {
        this.controlActionService = controlActionService;
    }

    @PostMapping
    public ResponseEntity<Void> ingestControlAction(@Valid @RequestBody RicControlActionDto action) {
        controlActionService.recordOrUpdate(action);
        return ResponseEntity.status(HttpStatus.ACCEPTED).build();
    }

    @GetMapping
    public List<RicControlActionDto> getRecentActions(@RequestParam(required = false) Long ueId) {
        return controlActionService.getRecentActions(ueId);
    }

    @GetMapping(value = "/stream", produces = MediaType.TEXT_EVENT_STREAM_VALUE)
    public SseEmitter streamActions() {
        return controlActionService.registerSseClient();
    }
}
