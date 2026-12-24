package br.com.openran.telemetry.repository;

import br.com.openran.telemetry.model.TelemetryEntity;
import org.springframework.data.jpa.repository.JpaRepository;
import org.springframework.data.jpa.repository.Query;
import java.util.List;

public interface TelemetryRepository extends JpaRepository<TelemetryEntity, Long> {
    boolean existsByEventId(String eventId);
    List<TelemetryEntity> findTop50ByOrderByMeasurementTimestampMsDescIdDesc();
    List<TelemetryEntity> findTop50ByUeIdOrderByMeasurementTimestampMsDescIdDesc(Long ueId);

    @Query("SELECT DISTINCT t.ueId FROM TelemetryEntity t ORDER BY t.ueId ASC")
    List<Long> findDistinctUeIds();
}
