# Header-only FRAM support for the v0.4 interface board (Infineon FM24CL16B).
# fram_odo_record.hpp is plain C++ (host-tested in common/test); fram_fm24cl16b.hpp needs esp-idf-lib/i2cdev,
# which the including app already has through its ads111x / tca95x5 dependencies.
idf_component_register(INCLUDE_DIRS "include")
