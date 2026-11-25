function [bits,back]=lnav_quantized(s,key,width,signed,scale)
value=lnav_number(s,key,-realmax,realmax,false);
q=round(value/scale);
lo=-double(signed)*2^(width-1);hi=2^(width-double(signed))-1;
if ~isfinite(q) || q<lo || q>hi
    error('gnss:LnavSemantic','Field exceeds broadcast width: %s',key);
end
bits=uint32(mod(q,2^width));back=q*scale;
end
