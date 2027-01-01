#pragma once
// The row order, event names and bindings all share this list.
#define PHOTO_PARTS(X) \
 X(doorLF,"@eo:doorLF@") X(doorRF,"@eo:doorRF@") \
 X(doorLR,"@eo:doorLR@") X(doorRR,"@eo:doorRR@") \
 X(hood,"@eo:hood@") X(trunk,"@eo:trunk@") X(roof,"@eo:roof@") \
 X(storage,"@eo:storage@") X(storageL,"@eo:storageL@") X(storageR,"@eo:storageR@") \
 X(wing,"@eo:wing@") X(airbrake,"@eo:airbrake@") X(vent,"@eo:vent@") \
 X(bodyventL,"@eo:bodyventL@") X(bodyventR,"@eo:bodyventR@") \
 X(windowLF,"@eo:windowLF@") X(windowRF,"@eo:windowRF@") \
 X(headlightL,"@eo:headlightL@") X(headlightR,"@eo:headlightR@")
#define PART_ID(id,label) PART_##id,
enum { PHOTO_PARTS(PART_ID) PART_COUNT };
#undef PART_ID
