package br.com.openran.telemetry.controller;

import br.com.openran.telemetry.dto.A1PolicyDto;
import br.com.openran.telemetry.service.A1PolicyService;
import jakarta.validation.Valid;
import org.springframework.http.MediaType;
import org.springframework.web.bind.annotation.*;
import org.springframework.web.servlet.mvc.method.annotation.SseEmitter;

import java.util.Map;

@RestController
@RequestMapping("/api/v1/a1/policies")
@CrossOrigin(origins = "${app.cors.allowed-origins}")
public class A1PolicyController {

    private final A1PolicyService policyService;

    public A1PolicyController(A1PolicyService policyService) {
        this.policyService = policyService;
    }

    @GetMapping("/active")
    public A1PolicyDto getActivePolicy() {
        return policyService.getActivePolicy();
    }

    @PutMapping("/active")
    public A1PolicyDto updateActivePolicy(@Valid @RequestBody A1PolicyDto policy) {
        return policyService.updateActivePolicy(policy);
    }

    @PostMapping("/active/ack")
    public A1PolicyDto acknowledgePolicy(@RequestBody(required = false) Map<String, Object> body) {
        Long updatedAt = (body != null && body.get("updatedAtMs") instanceof Number n)
                ? n.longValue()
                : null;
        return policyService.acknowledgeEnforcement(updatedAt);
    }

    @GetMapping(value = "/stream", produces = MediaType.TEXT_EVENT_STREAM_VALUE)
    public SseEmitter streamPolicyUpdates() {
        return policyService.registerSseClient();
    }
}
