package br.com.openran.telemetry.service;

import br.com.openran.telemetry.dto.KpmTelemetryEventDto;
import br.com.openran.telemetry.dto.KpmTelemetryEventDto.DerivedMetricsDto;
import br.com.openran.telemetry.dto.KpmTelemetryEventDto.EvaluationDto;
import br.com.openran.telemetry.dto.KpmTelemetryEventDto.RawMetricsDto;
import br.com.openran.telemetry.model.TelemetryEntity;
import br.com.openran.telemetry.repository.TelemetryRepository;
import org.springframework.dao.DataIntegrityViolationException;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;
import org.springframework.web.servlet.mvc.method.annotation.SseEmitter;

import java.io.IOException;
import java.time.Instant;
import java.util.List;
import java.util.concurrent.CopyOnWriteArrayList;

@Service
public class TelemetryIngestionService {

    private final TelemetryRepository repository;
    private final CopyOnWriteArrayList<SseEmitter> emitters = new CopyOnWriteArrayList<>();

    public TelemetryIngestionService(TelemetryRepository repository) {
        this.repository = repository;
    }

    @Transactional
    public boolean ingest(KpmTelemetryEventDto dto) {
        if (repository.existsByEventId(dto.eventId())) {
            return false;
        }

        TelemetryEntity entity = toEntity(dto);
        try {
            repository.save(entity);
        } catch (DataIntegrityViolationException ex) {
            return false;
        }

        broadcastSse(dto);
        return true;
    }

    public List<Long> getActiveUeIds() { return telemetryRepository.findDistinctUeIds(); }

    public List<KpmTelemetryEventDto> getRecentEvents(Long ueId) {
        return repository.findTop50ByOrderByMeasurementTimestampMsDescIdDesc()
                .stream()
                .map(this::toDto)
                .toList();
    }

    public SseEmitter registerSseClient() {
        SseEmitter emitter = new SseEmitter(0L);
        emitters.add(emitter);
        emitter.onCompletion(() -> emitters.remove(emitter));
        emitter.onTimeout(() -> emitters.remove(emitter));
        emitter.onError(e -> emitters.remove(emitter));
        return emitter;
    }

    private void broadcastSse(KpmTelemetryEventDto event) {
        for (SseEmitter emitter : emitters) {
            try {
                emitter.send(SseEmitter.event().name("kpm-event").data(event));
            } catch (IOException e) {
                emitters.remove(emitter);
            }
        }
    }

    private TelemetryEntity toEntity(KpmTelemetryEventDto dto) {
        TelemetryEntity e = new TelemetryEntity();
        e.setSchemaVersion(dto.schemaVersion());
        e.setEventId(dto.eventId());
        e.setSourceNodeId(dto.sourceNodeId());
        e.setMeasurementTimestampMs(dto.measurementTimestampMs());
        e.setIngestedAtMs(Instant.now().toEpochMilli());
        e.setE2IndicationLatencyUs(dto.e2IndicationLatencyUs());
        e.setUeId(dto.ueId());

        RawMetricsDto raw = dto.rawMetrics();
        e.setThroughputDlKbps(raw.throughputDlKbps());
        e.setThroughputUlKbps(raw.throughputUlKbps());
        e.setPrbDlUsed(raw.prbDlUsed());
        e.setPrbDlAvailable(raw.prbDlAvailable());
        e.setPrbUlUsed(raw.prbUlUsed());
        e.setPrbUlAvailable(raw.prbUlAvailable());
        e.setSinrDb(raw.sinrDb());
        e.setCqi(raw.cqi());
        e.setBlerDl(raw.blerDl());
        e.setRlcPacketDropRateDl(raw.rlcPacketDropRateDl());
        e.setPacketSuccessRateUl(raw.packetSuccessRateUl());

        if (dto.derivedMetrics() != null) {
            e.setPrbDlUsagePct(dto.derivedMetrics().prbDlUsagePct());
            e.setPrbUlUsagePct(dto.derivedMetrics().prbUlUsagePct());
        }

        EvaluationDto eval = dto.evaluation();
        e.setSlaThresholdDlKbps(eval.slaThresholdDlKbps());
        e.setDiagnosis(eval.diagnosis());
        e.setEvidence(eval.evidence());
        return e;
    }

    private KpmTelemetryEventDto toDto(TelemetryEntity e) {
        return new KpmTelemetryEventDto(
                e.getSchemaVersion(),
                e.getEventId(),
                e.getSourceNodeId(),
                e.getMeasurementTimestampMs(),
                e.getE2IndicationLatencyUs(),
                e.getUeId(),
                new RawMetricsDto(
                        e.getThroughputDlKbps(),
                        e.getThroughputUlKbps(),
                        e.getPrbDlUsed(),
                        e.getPrbDlAvailable(),
                        e.getPrbUlUsed(),
                        e.getPrbUlAvailable(),
                        e.getSinrDb(),
                        e.getCqi(),
                        e.getBlerDl(),
                        e.getRlcPacketDropRateDl(),
                        e.getPacketSuccessRateUl()
                ),
                new DerivedMetricsDto(
                        e.getPrbDlUsagePct(),
                        e.getPrbUlUsagePct()
                ),
                new EvaluationDto(
                        e.getSlaThresholdDlKbps(),
                        e.getDiagnosis(),
                        e.getEvidence()
                )
        );
    }
}
