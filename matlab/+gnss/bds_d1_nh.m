function chips=bds_d1_nh(nav)
%BDS_D1_NH Expand D1 bits into 1 ms binary symbols, starting on a bit edge.
% B1I ICD §5.2.1 and Figure 5-5. Apply the ranging code separately.
nav=bds_validate_bits(nav,0);
nh=uint8('00000100110101001110'-'0').';
chips=reshape(bitxor(repmat(nav,20,1),repmat(nh,1,numel(nav))),1,[]);
end
