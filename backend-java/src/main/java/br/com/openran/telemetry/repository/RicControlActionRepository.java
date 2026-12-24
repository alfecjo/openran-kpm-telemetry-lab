package br.com.openran.telemetry.repository;

import br.com.openran.telemetry.model.RicControlActionEntity;
import org.springframework.data.jpa.repository.JpaRepository;
import java.util.List;
import java.util.UUID;

public interface RicControlActionRepository extends JpaRepository<RicControlActionEntity, UUID> {
    List<RicControlActionEntity> findTop30ByOrderByCreatedAtMsDesc();
    List<RicControlActionEntity> findTop30ByUeIdOrderByCreatedAtMsDesc(Long ueId);
}
