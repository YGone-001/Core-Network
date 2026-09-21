const mongoose = require('mongoose');
const Schema = mongoose.Schema;
require('mongoose-long')(mongoose);

const TariffBalance = new Schema({
  imsi: { $type: String, unique: true, required: true },
  data_total: { $type: Schema.Types.Long, default: 0 },
  data_used: { $type: Schema.Types.Long, default: 0 },
  data_reserved: { $type: Schema.Types.Long, default: 0 },
  data_available: { $type: Schema.Types.Long, default: 0 },
  voice_total: { $type: Schema.Types.Long, default: 0 },
  voice_used: { $type: Schema.Types.Long, default: 0 },
  voice_reserved: { $type: Schema.Types.Long, default: 0 },
  voice_available: { $type: Schema.Types.Long, default: 0 },
  sms_total: { $type: Schema.Types.Long, default: 0 },
  sms_used: { $type: Schema.Types.Long, default: 0 },
  sms_available: { $type: Schema.Types.Long, default: 0 },
  version: { $type: Schema.Types.Long, default: 1 },
  created_at: Date,
  updated_at: Date
}, { typeKey: '$type', versionKey: false });

module.exports = mongoose.model('TariffBalance', TariffBalance, 'ocs_balances');
