#include "sm3dl/service_abi.h"

int main(void) {
  Sm3dlPicaWriteRegistersRequestV1 request = {0};
  Sm3dlInputReadStateResponseV1 input = {0};
  request.header.struct_size = (uint32_t)sizeof(request);
  request.header.schema_version = SM3DL_SERVICE_SCHEMA_V1;
  input.header.struct_size = (uint32_t)sizeof(input);
  return sizeof(Sm3dlServiceRequestHeaderV1) == 8U &&
                 sizeof(Sm3dlPayloadRangeV1) == 8U &&
                 request.header.struct_size != 0U &&
                 input.header.struct_size != 0U
             ? 0
             : 1;
}
