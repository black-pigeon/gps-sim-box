function wire=bds_d1_subframe(info)
%BDS_D1_SUBFRAME Add coding/interleaving to 224 prepacked D1 data bits.
% B1I ICD §5.2.2. Word 1: 15 uncoded bits plus one BCH word. Words 2–10:
% two 11-bit groups, encoded separately and interleaved in MSB order.
info=bds_validate_bits(info,224);
wire=zeros(1,300,'uint8');
wire(1:30)=[info(1:15) gnss.bds_bch15(info(16:26))];
for k=0:8
    first=27+k*22;
    a=gnss.bds_bch15(info(first:first+10));
    b=gnss.bds_bch15(info(first+11:first+21));
    wire(31+k*30:60+k*30)=reshape([a;b],1,30);
end
end
