function value=lnav_number(s,key,lo,hi,integer)
% Required finite, real numeric scalar; no silent defaults or saturation.
if ~isstruct(s) || ~isscalar(s) || ~isfield(s,key) ...
        || ~isnumeric(s.(key)) || ~isreal(s.(key)) || ~isscalar(s.(key)) ...
        || ~isfinite(s.(key))
    error('gnss:LnavSemantic','Missing or invalid scalar: %s',key);
end
value=double(s.(key));
if value<lo || value>hi || (integer && value~=fix(value))
    error('gnss:LnavSemantic','Field outside supported range: %s',key);
end
end
