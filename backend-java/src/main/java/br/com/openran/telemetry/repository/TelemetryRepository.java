package br.com.openran.telemetry.repository;

import br.com.openran.telemetry.model.TelemetryEntity;
import org.springframework.data.jpa.repository.JpaRepository;
import java.util.List;

public interface TelemetryRepository extends JpaRepository<TelemetryEntity, Long> {
    boolean existsByEventId(String eventId);
    List<TelemetryEntity> findTop50ByOrderByMeasurementTimestampMsDescIdDesc();
}