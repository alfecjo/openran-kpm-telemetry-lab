package br.com.openran.telemetry.repository;

import br.com.openran.telemetry.model.A1PolicyEntity;
import org.springframework.data.jpa.repository.JpaRepository;

public interface A1PolicyRepository extends JpaRepository<A1PolicyEntity, String> {
}
