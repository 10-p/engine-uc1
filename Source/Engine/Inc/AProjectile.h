	void BoundProjectileVelocity();
	virtual UBOOL ShrinkCollision(AActor *HitActor);
    virtual class AProjectile* GetAProjectile() { return this; } // sjs

	virtual void setPhysics( BYTE NewPhysics, AActor* NewFloor = NULL, FVector NewFloorV = FVector(0,0,1) );
